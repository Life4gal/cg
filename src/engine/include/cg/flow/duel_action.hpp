#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>

#include <cg/dsl/effect_ref.hpp>
#include <cg/dsl/special_summon_route.hpp>

#include <cg/execution/summon/special_summon_parameters.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// ================================================================
	// ---- 流程 ----
	// ================================================================

	// 空目的地只用于结束回合
	class AdvancePhaseAction
	{
	public:
		std::optional<domain::Phase> destination;

		[[nodiscard]] constexpr auto operator==(const AdvancePhaseAction&) const noexcept -> bool = default;
	};

	// ================================================================
	// ---- 出场:召唤 / 上级召唤 / 盖放 / 特殊召唤 / 反转召唤 ----
	// ================================================================

	// 通常召唤和盖放共用祭品及落点判定
	class NormalSummonAction
	{
	public:
		// 要出场的卡
		Handle card;
		// 落点
		domain::FieldColumn column;
		// 上级召唤的祭品;空 = 不需要祭品
		handles_type tributes;
		domain::NormalSummonType type;

		[[nodiscard]] auto operator==(const NormalSummonAction&) const noexcept -> bool = default;
	};

	// 玩家确认的完整手续,输入组按定义顺序排列
	class SpecialSummonAction
	{
	public:
		using parameters_type = execution::SpecialSummonParameters<handles_type>;

		using input_type = parameters_type::inputs_type;
		using synchro_materials_type = parameters_type::synchro_materials_type;
		using xyz_materials_type = parameters_type::xyz_materials_type;
		using link_materials_type = parameters_type::link_materials_type;

		Handle card;
		dsl::SpecialSummonRoute route;
		parameters_type parameters;
		domain::RelativePlayer player;
		domain::AnyMonsterPlacement placement;

		[[nodiscard]] auto operator==(const SpecialSummonAction&) const noexcept -> bool = default;
	};

	// 反转召唤:里侧守备 → 表侧攻击
	class FlipSummonAction
	{
	public:
		// 要反转召唤的卡
		Handle card;

		[[nodiscard]] constexpr auto operator==(const FlipSummonAction&) const noexcept -> bool = default;
	};

	// ================================================================
	// ---- 场上形态:表示形式变更 ----
	// ================================================================

	// 变更表示形式
	class ChangePositionAction
	{
	public:
		// 要变更的卡
		Handle card;
		// 目标表示形式(表侧攻击/表侧守备)
		domain::Position position;

		[[nodiscard]] constexpr auto operator==(const ChangePositionAction&) const noexcept -> bool = default;
	};

	// ================================================================
	// ---- 战斗 ----
	// ================================================================

	// 攻击宣言
	class DeclareAttackAction
	{
	public:
		// 攻击的怪兽
		Handle attacker;
		// 攻击对象;空 = 直接攻击
		std::optional<Handle> target;

		[[nodiscard]] auto operator==(const DeclareAttackAction&) const noexcept -> bool = default;
	};

	// ================================================================
	// ---- 发动与盖放 ----
	// ================================================================

	// 发动卡/效果
	class ActivateAction
	{
	public:
		// 发动源
		Handle card;
		// 要发动的效果
		dsl::EffectRef effect;

		[[nodiscard]] constexpr auto operator==(const ActivateAction&) const noexcept -> bool = default;
	};

	// 盖放魔法/陷阱
	class SetSpellTrapAction
	{
	public:
		// 要盖放的卡
		Handle card;
		// 落点(魔陷列/场地魔法区)
		domain::Placement placement;

		[[nodiscard]] auto operator==(const SetSpellTrapAction&) const noexcept -> bool = default;
	};

	// 权威执行与重放共用的完整动作,卡片由本局句柄定位
	class DuelAction : public std::variant<
				AdvancePhaseAction,
				NormalSummonAction,
				SpecialSummonAction,
				FlipSummonAction,
				ChangePositionAction,
				DeclareAttackAction,
				ActivateAction,
				SetSpellTrapAction
			>
	{
	public:
		using variant::variant;
	};
}
