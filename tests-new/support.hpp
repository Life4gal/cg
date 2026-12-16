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
#include <cg/execution/decision.hpp>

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
	class TestSelector : public execution::Selector
	{
	public:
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
		std::vector<execution::ChainDecision::size_type> chain_lengths{};
		std::vector<std::vector<execution::ChainChoice>> chain_windows{};

		// 未指定答复时返回越界下标,让意外的卷回询问暴露在测试中
		std::optional<std::size_t> replay_index{};
		std::size_t replay_calls{0};
		std::optional<domain::Player> replay_player{};
		std::optional<state::reference_slot_type> replay_attacker{};
		std::vector<execution::ReplayChoice> replay_choices{};

		[[nodiscard]] auto select_cards(
			domain::Player,
			const execution::Group& candidates,
			const std::size_t min,
			const std::size_t max
		) noexcept -> execution::Group override
		{
			calls += 1;
			if (decline_selection)
			{
				return {};
			}

			// 至少要 min 张;可选(min == 0)时测试默认"接受"
			const auto wanted = candidates.empty() ? std::size_t{0} : std::max(min, std::size_t{1});
			const auto count = std::min(select_max_on_call == calls ? max : wanted, candidates.size());
			if (select_last_on_call == calls)
			{
				return {candidates.end() - static_cast<std::ptrdiff_t>(count), candidates.end()};
			}

			return {candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count)};
		}

		[[nodiscard]] auto select_monster_location(
			domain::Player,
			state::reference_slot_type,
			const std::span<const domain::MonsterLocation> candidates
		) noexcept -> std::optional<domain::MonsterLocation> override
		{
			return candidates.empty() ? std::nullopt : std::optional{candidates.front()};
		}

		[[nodiscard]] auto select_monster_position(
			domain::Player,
			state::reference_slot_type,
			const std::span<const domain::Position> candidates
		) noexcept -> std::optional<domain::Position> override
		{
			return candidates.empty() ? std::nullopt : std::optional{candidates.front()};
		}

		[[nodiscard]] auto select_spell_trap_location(
			domain::Player,
			state::reference_slot_type,
			const std::span<const domain::SpellTrapLocation> candidates
		) noexcept -> std::optional<domain::SpellTrapLocation> override
		{
			return candidates.empty() ? std::nullopt : std::optional{candidates.front()};
		}

		[[nodiscard]] auto choose_chain(const execution::ChainDecision& decision) noexcept -> std::optional<std::size_t> override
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

			return invalid_chain_index ? decision.candidates.size() : 0;
		}

		[[nodiscard]] auto choose_replay(const execution::ReplayDecision& decision) noexcept -> std::size_t override
		{
			replay_calls += 1;
			replay_player = decision.player;
			replay_attacker = decision.attacker;
			replay_choices.assign(decision.candidates.begin(), decision.candidates.end());
			return replay_index.value_or(replay_choices.size());
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerDecision& decision) noexcept -> std::vector<std::size_t> override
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
