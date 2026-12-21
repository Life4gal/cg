#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/utility/variant.hpp>

#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/dsl/effect_ref.hpp>
#include <cg/dsl/special_summon_route.hpp>

#include <cg/flow/catalog_action.hpp>
#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// ================================================================
	// ---- 流程 ----
	// ================================================================

	// 未指定目的地时按默认路径推进,结束阶段则结束回合
	class AdvancePhaseAction
	{
	public:
		std::optional<domain::Phase> destination;

		[[nodiscard]] constexpr auto operator==(const AdvancePhaseAction&) const noexcept -> bool = default;
	};

	// ================================================================
	// ---- 出场:召唤 / 上级召唤 / 盖放 / 反转召唤 ----
	// ================================================================

	// 通常召唤:手牌 → 表侧攻击
	class NormalSummonAction
	{
	public:
		// 要出场的卡
		Handle card;
		// 落点(必须是表侧攻击)
		domain::FieldColumn column;
		// 上级召唤的祭品;空 = 不需要祭品
		handles_type tributes;

		[[nodiscard]] auto operator==(const NormalSummonAction&) const noexcept -> bool = default;
	};

	// 盖放:手牌 → 里侧守备
	class SetSummonAction
	{
	public:
		// 要出场的卡
		Handle card;
		// 落点(必须是里侧守备)
		domain::FieldColumn column;
		// 上级召唤的祭品;空 = 不需要祭品
		handles_type tributes;

		[[nodiscard]] auto operator==(const SetSummonAction&) const noexcept -> bool = default;
	};

	// 反转召唤:里侧守备 → 表侧攻击
	class FlipSummonAction
	{
	public:
		// 要反转召唤的卡
		Handle card;

		[[nodiscard]] constexpr auto operator==(const FlipSummonAction&) const noexcept -> bool = default;
	};

	// 玩家确认的完整手续,输入组按定义顺序排列
	// 直接提交,无需展开目录组合
	class SpecialSummonAction
	{
	public:
		Handle card;
		dsl::SpecialSummonRoute route;
		std::vector<handles_type> inputs;
		domain::RelativePlayer player;
		domain::AnyMonsterPlacement placement;

		[[nodiscard]] auto operator==(const SpecialSummonAction&) const noexcept -> bool = default;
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

	// 动作参数:每个种类只有自己用得到的字段,互斥关系由 variant 保证
	// - 顺序按种类分组:流程 → 出场 → 场上形态 → 战斗 → 发动/盖放
	// - 按枚举顺序排列,下方逐项校验对应关系
	class CatalogActionPayload : public std::variant<
				AdvancePhaseAction,
				NormalSummonAction,
				SetSummonAction,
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

	static_assert(utility::variant_size_v<CatalogActionPayload> == magic_enum::enum_count<CatalogAction>());
	static_assert(std::to_underlying(CatalogAction::ADVANCE_PHASE) == utility::variant_index_v<AdvancePhaseAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::NORMAL_SUMMON) == utility::variant_index_v<NormalSummonAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::SET_SUMMON) == utility::variant_index_v<SetSummonAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::FLIP_SUMMON) == utility::variant_index_v<FlipSummonAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::CHANGE_POSITION) == utility::variant_index_v<ChangePositionAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::DECLARE_ATTACK) == utility::variant_index_v<DeclareAttackAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::ACTIVATE) == utility::variant_index_v<ActivateAction, CatalogActionPayload>);
	static_assert(std::to_underlying(CatalogAction::SET_SPELL_TRAP) == utility::variant_index_v<SetSpellTrapAction, CatalogActionPayload>);

	// 一条具体候选:通过判定就是可直接提交的动作
	// - available=false 时给 reason,显示端据此置灰并说明原因
	class CatalogEntry
	{
	public:
		CatalogActionPayload action;
		bool available;
		std::optional<domain::RejectReason> reason;
	};

	class CatalogEntries : public std::vector<CatalogEntry>
	{
	public:
		using vector::vector;
	};

	// 动作种类(给显示端与测试用;种类与 payload 一一对应,不会漂移)
	[[nodiscard]] constexpr auto catalog_action_of(const CatalogActionPayload& action) noexcept -> CatalogAction
	{
		return static_cast<CatalogAction>(action.index());
	}
}
