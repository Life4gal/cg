#pragma once

#include <array>
#include <optional>
#include <span>

#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

namespace cg::flow
{
	// 回合状态机:回合玩家/回合ID/阶段
	class Turn
	{
	public:
		static_assert(std::to_underlying(domain::Phase::DRAW) == 0);

		// 完整阶段顺序
		constexpr static std::array full_order
		{
				domain::Phase::DRAW,
				domain::Phase::STANDBY,
				domain::Phase::MAIN_1,
				domain::Phase::BATTLE,
				domain::Phase::MAIN_2,
				domain::Phase::END,
		};

		// 第一回合阶段顺序(无战斗阶段)
		constexpr static std::array first_order
		{
				domain::Phase::DRAW,
				domain::Phase::STANDBY,
				domain::Phase::MAIN_1,
				domain::Phase::END,
		};

	private:
		// 当前回合玩家 -- 逐回合切换
		domain::Player turn_player_;
		// 当前回合数/ID
		domain::TurnId turn_id_;
		// 当前阶段
		domain::Phase phase_;

	public:
		// 指定先手玩家/开始回合/所处阶段
		Turn(domain::Player first_player, domain::TurnId turn_id, domain::Phase phase) noexcept;

		// 指定先手玩家,从第一回合抽牌阶段开始
		explicit Turn(domain::Player first_player) noexcept;

		// =================================
		// ---- 查询 ----
		// =================================

		// 当前回合玩家
		[[nodiscard]] auto turn_player() const noexcept -> domain::Player;
		// 当前回合数/ID
		[[nodiscard]] auto turn_id() const noexcept -> domain::TurnId;
		// 当前是否是第一回合
		[[nodiscard]] auto is_first_turn() const noexcept -> bool;
		// 当前阶段
		[[nodiscard]] auto phase() const noexcept -> domain::Phase;

		// 当前回合的完整阶段顺序
		[[nodiscard]] auto available_phase_order() const noexcept -> std::span<const domain::Phase>;
		// 当前阶段可直接进入的阶段,默认路径排在首位
		[[nodiscard]] auto next_phases() const noexcept -> std::span<const domain::Phase>;
		// 默认的下一阶段,结束阶段返回空
		[[nodiscard]] auto next_phase() const noexcept -> std::optional<domain::Phase>;

		// =================================
		// ---- 推进 ----
		// =================================

		// 推进到下一个阶段
		// 返回是否成功,已经是最后一个阶段时失败,此时需要使用end_turn结束回合
		auto advance_phase() noexcept -> bool;
		auto advance_phase(domain::Phase destination) noexcept -> bool;

		// 结束当前回合
		// 当且仅当 phase == domain::Phase::END 时有效
		auto end_turn() noexcept -> bool;
	};
}
