#pragma once

#include <array>
#include <optional>

#include <cg/domain/phase.hpp>

namespace cg::flow
{
	// 战斗/伤害步骤状态机
	// - 战斗步骤:开始 -> 战斗 -> 伤害 -> 结束
	// - 伤害步骤只在"伤害"步骤内有效:开始 -> 计算前 -> 计算时 -> 计算后 -> 结束
	class Battle
	{
	public:
		constexpr static std::array step_order
		{
				domain::BattleStep::START,
				domain::BattleStep::BATTLE,
				domain::BattleStep::DAMAGE,
				domain::BattleStep::END,
		};

		constexpr static std::array damage_step_order
		{
				domain::DamageStep::START,
				domain::DamageStep::BEFORE_CALCULATION,
				domain::DamageStep::PERFORM_CALCULATION,
				domain::DamageStep::AFTER_CALCULATION,
				domain::DamageStep::END,
		};

	private:
		// 当前战斗步骤
		domain::BattleStep battle_step_;
		// 当前伤害步骤 -- 仅在 battle_step_ == DAMAGE 时有效
		domain::DamageStep damage_step_;

	public:
		// 从指定战斗步骤和指定伤害步骤构造
		// - 伤害步骤只在战斗步骤为 DAMAGE 时有意义,其他情况一律取START
		explicit(false) Battle(domain::BattleStep battle_step, domain::DamageStep damage_step = domain::DamageStep::START) noexcept;

		Battle() noexcept;

		// 当前战斗步骤
		[[nodiscard]] auto battle_step() const noexcept -> domain::BattleStep;

		// 下一个战斗步骤;已是最后一步返回null-opt
		[[nodiscard]] auto next_battle_step() const noexcept -> std::optional<domain::BattleStep>;

		// 推进到下一个战斗步骤;进入"DAMAGE"时重置伤害步骤
		auto advance_battle_step() noexcept -> bool;

		// 是否处于伤害步骤
		[[nodiscard]] auto is_in_damage_step() const noexcept -> bool;

		// 当前伤害步骤 -- 仅在伤害步骤内有效
		[[nodiscard]] auto damage_step() const noexcept -> domain::DamageStep;

		// 下一个伤害步骤;已是最后一步返回null-opt
		[[nodiscard]] auto next_damage_step() const noexcept -> std::optional<domain::DamageStep>;

		// 推进到下一个伤害步骤;不在伤害步骤内返回false
		auto advance_damage_step() noexcept -> bool;
	};
}
