#pragma once

#include <variant>
#include <vector>

#include <cg/domain/player.hpp>

#include <cg/state/slot.hpp>

#include <cg/execution/value.hpp>

namespace cg::execution
{
	// ================================================================
	// 效果结算后仍待执行的动作
	//
	// 效果不能在结算中途挂起,也不能直接驱动流程层的动作(那属于flow),
	// 所以"结算产生的、还要玩家/流程层继续做的事"统一放进这个队列,
	// 由流程层在连锁结算后逐个开窗口处理
	//
	// 与 PendingEvent 的分工:
	// - PendingEvent: "已经发生的事实",用来开时点(诱发效果)
	// - PendingAction: "还没发生的动作",由流程层执行(可能要问玩家)
	// ================================================================

	// 追加一次通常召唤
	class AdditionalNormalSummonRequestAction
	{
	public:
		// 谁可以召唤
		domain::Player player;
		// 是否占用本回合的通常召唤权
		bool consume_turn_limit;
		// 候选卡(效果已按自己的条件筛好)
		Group candidates;
	};

	// 无效一次召唤(作用于流程层已宣告、尚未成立的召唤)
	class NegateSummonAction
	{
	public:
		// 被无效的召唤卡
		state::reference_slot_type card;
	};

	// 变更进行中攻击的攻击对象(效果行为)
	class ChangeAttackTargetAction
	{
	public:
		// 新的攻击对象
		state::reference_slot_type target;
	};

	// 无效进行中的攻击(效果行为)
	class NegateAttackAction {};

	// 待执行动作
	class PendingAction : public std::variant<
				AdditionalNormalSummonRequestAction,
				NegateSummonAction,
				ChangeAttackTargetAction,
				NegateAttackAction
			>
	{
	public:
		using variant::variant;
	};

	class PendingActionList : public std::vector<PendingAction>
	{
	public:
		using vector::vector;
	};
}
