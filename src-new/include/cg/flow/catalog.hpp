#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/utility/functional.hpp>
#include <cg/utility/variant.hpp>

#include <cg/domain/field.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/dsl/effect_ref.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 推进阶段:无参数
	class AdvancePhaseAction
	{
	public:
		[[nodiscard]] constexpr auto operator==(const AdvancePhaseAction&) const noexcept -> bool = default;
	};

	// 通常召唤/盖放/上级召唤
	class NormalSummonAction
	{
	public:
		// 要出场的卡
		Handle card;
		// 落点(召唤 = 表侧攻击;盖放 = 里侧守备)
		domain::MonsterPlacement placement;
		// 上级召唤的祭品;空 = 不需要祭品
		std::vector<Handle> tributes;

		[[nodiscard]] auto operator==(const NormalSummonAction&) const noexcept -> bool = default;
	};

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
	class CatalogActionPayload : public std::variant<
				AdvancePhaseAction,
				NormalSummonAction,
				DeclareAttackAction,
				ActivateAction,
				SetSpellTrapAction
			>
	{
	public:
		using variant::variant;
	};

	// 可提交的动作种类(与 CatalogActionPayload 的候选一一对应)
	enum class CatalogAction : std::uint8_t
	{
		// 推进阶段(含结束回合)
		ADVANCE_PHASE = utility::variant_index_v<AdvancePhaseAction, CatalogActionPayload>,
		// 通常召唤/盖放/上级召唤
		NORMAL_SUMMON = utility::variant_index_v<NormalSummonAction, CatalogActionPayload>,
		// 攻击宣言
		DECLARE_ATTACK = utility::variant_index_v<DeclareAttackAction, CatalogActionPayload>,
		// 发动卡/效果
		ACTIVATE = utility::variant_index_v<ActivateAction, CatalogActionPayload>,
		// 盖放魔法/陷阱
		SET_SPELL_TRAP = utility::variant_index_v<SetSpellTrapAction, CatalogActionPayload>,
	};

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
