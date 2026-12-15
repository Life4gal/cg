#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include <cg/content/card_library.hpp>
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

	// 临时替换卡库的根目录集合,析构时原样恢复
	// - CardLibrary 是进程级单例,默认根 "cards" 会遮蔽测试目录
	class RootsGuard
	{
	private:
		std::vector<std::filesystem::path> saved_;

	public:
		explicit RootsGuard(const std::span<const std::filesystem::path> roots)
		{
			auto& library = content::CardLibrary::instance();

			saved_ = library.roots();
			for (const auto& root: saved_)
			{
				library.remove_root(root);
			}

			for (const auto& root: roots)
			{
				library.add_root(root);
			}
		}

		RootsGuard(const RootsGuard&) = delete;
		auto operator=(const RootsGuard&) -> RootsGuard& = delete;
		RootsGuard(RootsGuard&&) = delete;
		auto operator=(RootsGuard&&) -> RootsGuard& = delete;

		~RootsGuard() noexcept
		{
			auto& library = content::CardLibrary::instance();

			for (const auto& root: library.roots())
			{
				library.remove_root(root);
			}

			for (const auto& root: saved_)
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
	class TestSelector final : public execution::Selector
	{
	public:
		// select_cards 被调用次数(验证"判定不消耗玩家决策")
		std::size_t calls{0};
		// 模拟玩家返回空组,包括必须选卡时的非法答复
		bool decline_selection{false};
		std::optional<std::size_t> select_last_on_call{};
		std::optional<std::size_t> select_max_on_call{};

		// 连锁窗口:接受前 N 次;同时记录每次的候选
		std::size_t chain_accepts{0};
		bool invalid_chain_index{false};
		std::vector<execution::ChainDecision::size_type> chain_lengths{};
		std::vector<std::vector<execution::ChainChoice>> chain_windows{};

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

			if (chain_windows.back().empty() || chain_accepts == 0)
			{
				return std::nullopt;
			}

			chain_accepts -= 1;

			return invalid_chain_index ? decision.candidates.size() : 0;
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
