#pragma once

#include <span>
#include <variant>

#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/slot.hpp>

#include <cg/dsl/effect_ref.hpp>

#include <cg/execution/effect_source.hpp>
#include <cg/execution/event.hpp>

namespace cg::execution
{
	// 所有问题都借用规则调用方的候选,有效期到本次答复或本局关闭为止

	// ==========================================================================================================
	// 触发效果
	// ==========================================================================================================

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
	class TriggerOrderDecision
	{
	public:
		// 需要做出选择的玩家
		domain::Player player;
		// true = 选发组(可选子集);false = 必发组(必须全选,仅决定顺序)
		bool optional;
		// 候选;驱动返回的索引指向此列表,顺序即发动顺序
		std::span<const TriggerChoice> candidates;
	};

	// ==========================================================================================================
	// 连锁
	// ==========================================================================================================

	// 一个可以追加到连锁上的候选效果
	class ChainResponseChoice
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
	class ChainResponseDecision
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
		std::span<const ChainResponseChoice> candidates;
	};

	// ==========================================================================================================
	// 攻击
	// ==========================================================================================================

	// 卷回时放弃是一个独立选项,直击也可以和攻击怪兽同时可选
	class CancelAttack {};

	class DirectAttack {};

	class AttackMonster
	{
	public:
		state::reference_slot_type target;
	};

	class AttackReplayChoice : public std::variant<CancelAttack, DirectAttack, AttackMonster>
	{
	public:
		using variant::variant;
	};

	class AttackReplayDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type attacker;
		std::span<const AttackReplayChoice> candidates;
	};

	// ==========================================================================================================
	// 选卡
	// ==========================================================================================================

	// 由发起选择的规则指定,筛选后的候选所在区域不足以判断可见范围
	enum class CardSelectionKind : std::uint8_t
	{
		ORDINARY,
		OWN_DECK_SEARCH,
	};

	class CardSelectionDecision
	{
	public:
		domain::Player player;
		CardSelectionKind kind;
		std::size_t min;
		std::size_t max;
		std::span<const state::reference_slot_type> candidates;
	};

	// ==========================================================================================================
	// 选择区域和表示形式
	// ==========================================================================================================

	class MonsterLocationDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		std::span<const domain::MonsterLocation> candidates;
	};

	class MonsterPositionDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		std::span<const domain::Position> candidates;
	};

	// ==========================================================================================================
	// 玩家决策
	// ==========================================================================================================

	class Decision : public std::variant<
				TriggerOrderDecision,
				ChainResponseDecision,
				AttackReplayDecision,
				CardSelectionDecision,
				MonsterLocationDecision,
				MonsterPositionDecision
			>
	{
	public:
		using variant::variant;
	};
}
