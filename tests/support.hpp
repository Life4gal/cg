#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include <cg/content/environment.hpp>
#include <cg/execution/decision_driver.hpp>

namespace cg::test
{
	// 写一个卡脚本文件(文件名即卡密)
	inline auto write_script(const std::filesystem::path& directory, const std::string_view name, const std::string_view text) -> void
	{
		std::ofstream stream{directory / name, std::ios::binary};
		stream << text;
	}

	// 临时目录:构造时清空,析构时删除
	class TempDirectory
	{
	private:
		std::filesystem::path path_;

	public:
		explicit TempDirectory(const std::string_view name)
			: path_{std::filesystem::temp_directory_path() / name}
		{
			std::filesystem::remove_all(path_);
			std::filesystem::create_directories(path_);
		}

		TempDirectory(const TempDirectory&) = delete;
		auto operator=(const TempDirectory&) -> TempDirectory& = delete;
		TempDirectory(TempDirectory&&) = delete;
		auto operator=(TempDirectory&&) -> TempDirectory& = delete;

		~TempDirectory()
		{
			std::error_code code{};
			std::filesystem::remove_all(path_, code);
		}

		[[nodiscard]] auto path() const noexcept -> const std::filesystem::path&
		{
			return path_;
		}
	};

	// 每个测试独立指定根目录,同一环境内可共享缓存
	class TestEnvironment : public content::Environment
	{
	public:
		explicit TestEnvironment(const std::span<const std::filesystem::path> roots)
		{
			for (const auto& root: library.roots())
			{
				library.remove_root(root);
			}
			for (const auto& root: roots)
			{
				library.add_root(root);
			}
		}
	};

	// 测试用选择器:
	// - 选卡:取候选前 min 张;可选(min == 0)时默认接受 1 张
	// - 落点:取第一个候选
	// - 连锁:默认放过;可用 chain_accepts 指定"接受几次"
	// - 触发组:全选
	class TestSelector
	{
		static auto answer(void* context, const execution::Decision& question) noexcept -> execution::DecisionWait::indices_type
		{
			auto& selector = *static_cast<TestSelector*>(context);
			return std::visit(
				[&](const auto& decision) noexcept -> execution::DecisionWait::indices_type
				{
					using decision_type = std::decay_t<decltype(decision)>;
					if constexpr (std::same_as<decision_type, execution::TriggerOrderDecision>)
					{
						return selector.choose_triggers(decision);
					}
					else if constexpr (std::same_as<decision_type, execution::ChainResponseDecision>)
					{
						const auto choice = selector.choose_chain(decision);
						return choice ? execution::DecisionWait::indices_type{*choice} : execution::DecisionWait::indices_type{};
					}
					else if constexpr (std::same_as<decision_type, execution::AttackReplayDecision>)
					{
						return {selector.choose_replay(decision)};
					}
					else if constexpr (std::same_as<decision_type, execution::CardSelectionDecision>)
					{
						const auto selected = selector.select_cards(decision);
						execution::DecisionWait::indices_type indices{};
						for (const auto card: selected)
						{
							const auto found = std::ranges::find_if(
								decision.candidates,
								[&](const auto candidate) noexcept
								{
									return &candidate.get() == &card.get();
								}
							);
							// 非候选保留越界下标,交给驱动拒绝整组答复
							indices.push_back(static_cast<execution::DecisionWait::indices_type::value_type>(found - decision.candidates.begin()));
						}
						return indices;
					}
					else if constexpr (std::same_as<decision_type, execution::OverlaySelectionDecision>)
					{
						return decision.candidates.empty() ? execution::DecisionWait::indices_type{} : execution::DecisionWait::indices_type{0};
					}
					else if constexpr (std::same_as<decision_type, execution::SpellTrapLocationDecision>)
					{
						return {0};
					}
					else if constexpr (std::same_as<decision_type, execution::XyzProcedureDecision>)
					{
						return {0};
					}
					else if constexpr (requires { decision.selection.get().requirement; })
					{
						const auto& selection = decision.selection.get();
						execution::DecisionWait::indices_type indices;
						while (!selection.accepts(indices))
						{
							const auto count = selection.requirement.candidates.size();
							std::size_t i = 0;
							for (; i < count; ++i)
							{
								indices.push_back(i);
								if (selection.can_finish(indices))
								{
									break;
								}
								indices.pop_back();
							}
							if (i == count)
							{
								return {};
							}
						}
						return indices;
					}
					else if constexpr (std::same_as<decision_type, execution::MonsterLocationDecision>)
					{
						const auto choice = selector.select_monster_location(decision);
						const auto found = choice ? std::ranges::find(decision.candidates, *choice) : decision.candidates.end();
						return found == decision.candidates.end()
							       ? execution::DecisionWait::indices_type{}
							       : execution::DecisionWait::indices_type{static_cast<std::size_t>(found - decision.candidates.begin())};
					}
					else
					{
						const auto choice = selector.select_monster_position(decision);
						const auto found = choice ? std::ranges::find(decision.candidates, *choice) : decision.candidates.end();
						return found == decision.candidates.end()
							       ? execution::DecisionWait::indices_type{}
							       : execution::DecisionWait::indices_type{static_cast<std::size_t>(found - decision.candidates.begin())};
					}
				},
				question
			);
		}

	public:
		execution::DecisionWait wait;
		execution::DecisionDriver decisions;

		TestSelector() noexcept
			: wait{this, &answer}, decisions{wait} {}

		virtual ~TestSelector() noexcept = default;

		// select_cards 被调用次数(验证"判定不消耗玩家决策")
		std::size_t calls{0};
		// 模拟玩家返回空组,包括必须选卡时的非法答复
		bool decline_selection{false};
		std::optional<std::size_t> select_last_on_call{};
		std::optional<std::size_t> select_max_on_call{};

		// 连锁窗口:先放过指定次数的非空候选,再接受前 N 次
		std::size_t chain_passes{0};
		std::size_t chain_accepts{0};
		bool invalid_chain_index{false};
		std::vector<execution::ChainResponseDecision::size_type> chain_lengths{};
		std::vector<std::vector<execution::ChainResponseChoice>> chain_windows{};

		// 未指定答复时返回越界下标,让意外的卷回询问暴露在测试中
		std::optional<std::size_t> replay_index{};
		std::size_t replay_calls{0};
		std::optional<domain::Player> replay_player{};
		std::optional<state::reference_slot_type> replay_attacker{};
		std::vector<execution::AttackReplayDecision::choice_type> replay_choices{};

		[[nodiscard]] virtual auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group
		{
			const auto candidates = decision.candidates;
			calls += 1;
			if (decline_selection)
			{
				return {};
			}

			// 至少要 min 张;可选(min == 0)时测试默认"接受"
			const auto wanted = candidates.empty() ? std::size_t{0} : std::max(decision.min, std::size_t{1});
			const auto count = std::min(select_max_on_call == calls ? decision.max : wanted, candidates.size());
			if (select_last_on_call == calls)
			{
				return {candidates.end() - static_cast<std::ptrdiff_t>(count), candidates.end()};
			}

			return {candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count)};
		}

		[[nodiscard]] virtual auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::AnyMonsterLocation>
		{
			return decision.candidates.empty() ? std::nullopt : std::optional{decision.candidates.front()};
		}

		[[nodiscard]] virtual auto select_monster_position(const execution::MonsterPositionDecision& decision) noexcept -> std::optional<domain::Position>
		{
			return decision.candidates.empty() ? std::nullopt : std::optional{decision.candidates.front()};
		}

		[[nodiscard]] virtual auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t>
		{
			chain_windows.emplace_back(decision.candidates.begin(), decision.candidates.end());
			chain_lengths.push_back(decision.length);

			if (decision.candidates.empty() || chain_accepts == 0)
			{
				return std::nullopt;
			}
			if (chain_passes != 0)
			{
				chain_passes -= 1;
				return std::nullopt;
			}

			chain_accepts -= 1;

			return invalid_chain_index ? std::optional<std::size_t>{decision.candidates.size()} : std::optional<std::size_t>{0};
		}

		[[nodiscard]] virtual auto choose_replay(const execution::AttackReplayDecision& decision) noexcept -> std::size_t
		{
			replay_calls += 1;
			replay_player = decision.player;
			replay_attacker = decision.attacker;
			replay_choices.assign(decision.candidates.begin(), decision.candidates.end());
			return replay_index.value_or(replay_choices.size());
		}

		[[nodiscard]] virtual auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t>
		{
			return
					decision.candidates |
					std::views::enumerate |
					std::views::keys |
					std::views::transform(
						[](const auto index) noexcept -> std::size_t
						{
							return index;
						}
					) |
					std::ranges::to<std::vector<std::size_t>>();
		}
	};
}
