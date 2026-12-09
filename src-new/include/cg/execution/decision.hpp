#pragma once

#include <optional>
#include <span>

#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/execution/effect_source.hpp>
#include <cg/execution/event.hpp>
#include <cg/execution/value.hpp>

namespace cg::execution
{
	// 能否发动
	enum class Feasibility : std::uint8_t
	{
		// 条件成立、代价可支付、对象可选定
		FEASIBLE,
		// 确定不可行
		INFEASIBLE,
		// 判定需要本地未知信息(投影执行):不猜可行或不可行,交给权威方
		UNKNOWN,
	};

	// 发动判定结果
	class ActivationCheck
	{
	public:
		Feasibility verdict;
		// 仅 INFEASIBLE 时有意义
		std::optional<domain::RejectReason> reason;

		[[nodiscard]] auto feasible() const noexcept -> bool
		{
			return verdict == Feasibility::FEASIBLE;
		}

		[[nodiscard]] auto rejected() const noexcept -> bool
		{
			return verdict == Feasibility::INFEASIBLE;
		}
	};

	// 一个可选择的触发效果
	class TriggerChoice
	{
	public:
		// 控制者
		domain::Player controller;
		// 效果来源
		EffectSource source;
		// 触发事件快照(触发源 + 事件关联卡)
		EventWindow window;
		// 选发/必发
		bool optional;
	};

	// 当前需要外部驱动决策的一组触发(SEGOC的同一优先级组)
	class TriggerDecision
	{
	public:
		// 需要做出选择的玩家
		domain::Player player;
		// true = 选发组(可选子集);false = 必发组(必须全选,仅决定顺序)
		bool optional;
		// 候选;驱动返回的索引指向此列表,顺序即发动顺序
		// - 仅在本次回调期间有效,驱动不得保存 span
		std::span<const TriggerChoice> candidates;
	};

	class Selector
	{
	public:
		Selector() noexcept = default;

		Selector(const Selector&) noexcept = delete;
		auto operator=(const Selector&) noexcept -> Selector& = delete;
		Selector(Selector&&) noexcept = default;
		auto operator=(Selector&&) noexcept -> Selector& = default;

		virtual ~Selector() noexcept = default;

		[[nodiscard]] virtual auto select_cards(domain::Player player, const Group& candidates, std::size_t min, std::size_t max) noexcept -> Group = 0;

		// 选择怪兽区域(主怪兽区/额外怪兽区的候选由调用方限定)
		[[nodiscard]] virtual auto select_monster_location(
			domain::Player player,
			state::reference_slot_type card,
			std::span<const domain::MonsterLocation> candidates
		) noexcept -> std::optional<domain::MonsterLocation> = 0;

		// 选择魔法/陷阱区域
		[[nodiscard]] virtual auto select_spell_trap_location(
			domain::Player player,
			state::reference_slot_type card,
			std::span<const domain::SpellTrapLocation> candidates
		) noexcept -> std::optional<domain::SpellTrapLocation> = 0;

		// 必发组必须返回全部索引;选发组可返回空
		[[nodiscard]] virtual auto choose_triggers(const TriggerDecision& decision) noexcept -> std::vector<std::size_t> = 0;
	};
}
