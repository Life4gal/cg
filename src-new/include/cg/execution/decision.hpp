#pragma once

#include <optional>
#include <span>
#include <variant>

#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/state/slot.hpp>

#include <cg/dsl/effect_ref.hpp>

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

	// 一个可以追加到连锁上的候选效果
	class ChainChoice
	{
	public:
		// 效果来源卡
		state::reference_slot_type source;
		// 效果引用
		dsl::EffectRef effect;
		// 该效果的咒文速度
		domain::EffectSpeed speed;
	};

	// 连锁窗口:持有优先权的玩家可以追加一环,也可以放过
	class ChainDecision
	{
	public:
		// FIXME: 定义在合适的位置
		using size_type = std::uint16_t;
		constexpr static size_type max_length = 64;

		// 持有优先权的玩家
		domain::Player player;
		// 当前已成立的环数(0 = 还没有任何环)
		size_type length;
		// 新环必须达到的速度下限(已有环时为最后一环的速度;否则NONE)
		domain::EffectSpeed speed;
		// 候选;驱动返回的下标指向此列表,返回空 = 放过
		// - 仅在本次回调期间有效,驱动不得保存 span
		std::span<const ChainChoice> candidates;
	};

	// 卷回时放弃是一个独立选项,直击也可以和攻击怪兽同时可选
	class CancelAttack {};

	class DirectAttack {};

	class AttackMonster
	{
	public:
		state::reference_slot_type target;
	};

	class ReplayChoice : public std::variant<CancelAttack, DirectAttack, AttackMonster>
	{
	public:
		using variant::variant;
	};

	class ReplayDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type attacker;
		// 仅在本次回调期间有效,驱动不得保存 span
		std::span<const ReplayChoice> candidates;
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

		// 怪兽落点确定后仍有多种合法表示形式时询问
		[[nodiscard]] virtual auto select_monster_position(
			domain::Player player,
			state::reference_slot_type card,
			std::span<const domain::Position> candidates
		) noexcept -> std::optional<domain::Position> = 0;

		// 选择魔法/陷阱区域
		[[nodiscard]] virtual auto select_spell_trap_location(
			domain::Player player,
			state::reference_slot_type card,
			std::span<const domain::SpellTrapLocation> candidates
		) noexcept -> std::optional<domain::SpellTrapLocation> = 0;

		// 必发组必须返回全部索引;选发组可返回空
		[[nodiscard]] virtual auto choose_triggers(const TriggerDecision& decision) noexcept -> std::vector<std::size_t> = 0;

		// 连锁窗口:返回要追加的候选下标;返回空 = 放过本次优先权
		[[nodiscard]] virtual auto choose_chain(const ChainDecision& decision) noexcept -> std::optional<std::size_t> = 0;

		// 返回本次卷回的候选下标,包括选择放弃时
		[[nodiscard]] virtual auto choose_replay(const ReplayDecision& decision) noexcept -> std::size_t = 0;
	};
}
