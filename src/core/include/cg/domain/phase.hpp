#pragma once

#include <algorithm>
#include <array>
#include <span>

namespace cg::domain
{
	// ==================================================================================================================================================================================
	// 定义
	// ==================================================================================================================================================================================

	// 回合ID
	enum class TurnId : std::uint16_t {};

	// 回合阶段
	enum class Phase : std::uint8_t
	{
		// 抽卡阶段
		DRAW,
		// 准备阶段
		STANDBY,
		// 主要阶段1
		MAIN_1,
		// 战斗阶段
		BATTLE,
		// 主要阶段2
		MAIN_2,
		// 结束阶段
		END,
	};

	// 战斗步骤
	// phase == Phase::BATTLE
	enum class BattleStep : std::uint8_t
	{
		// 开始阶段
		START,
		// 战斗阶段
		BATTLE,
		// 伤害计算阶段
		DAMAGE,
		// 结束阶段
		END,
	};

	// 伤害步骤
	// battle_step == BattleStep::DAMAGE
	enum class DamageStep : std::uint8_t
	{
		// 伤害步骤开始
		START,
		// 伤害计算前
		BEFORE_CALCULATION,
		// 伤害计算时
		PERFORM_CALCULATION,
		// 伤害计算后
		AFTER_CALCULATION,
		// 伤害步骤结束
		END,
	};

	// ==================================================================================================================================================================================
	// 常量
	// ==================================================================================================================================================================================

	// ==================================================================================================================================================================================
	// 函数
	// ==================================================================================================================================================================================

	[[nodiscard]] constexpr auto is_main_phase(const Phase phase) noexcept -> bool
	{
		return phase == Phase::MAIN_1 || phase == Phase::MAIN_2;
	}

	// 完整阶段顺序
	constexpr std::array full_phase_order
	{
			Phase::DRAW,
			Phase::STANDBY,
			Phase::MAIN_1,
			Phase::BATTLE,
			Phase::MAIN_2,
			Phase::END,
	};

	// 第一回合阶段顺序(无战斗阶段)
	constexpr std::array first_phase_order
	{
			Phase::DRAW,
			Phase::STANDBY,
			Phase::MAIN_1,
			Phase::END,
	};

	[[nodiscard]] constexpr auto phase_order(const TurnId turn) noexcept -> std::span<const Phase>
	{
		if (turn == TurnId{1})
		{
			return first_phase_order;
		}

		return full_phase_order;
	}

	[[nodiscard]] constexpr auto next_phases(const TurnId turn, const Phase phase) noexcept -> std::span<const Phase>
	{
		if (phase == Phase::MAIN_1 && turn != TurnId{1})
		{
			constexpr static std::array choices{Phase::BATTLE, Phase::END};
			return choices;
		}

		const auto phases = phase_order(turn);
		const auto it = std::ranges::find(phases, phase);
		if (it == phases.end() || std::next(it) == phases.end())
		{
			return {};
		}

		return {std::next(it), 1};
	}
}
