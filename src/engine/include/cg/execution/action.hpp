#pragma once

#include <variant>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/slot.hpp>

#include <cg/execution/value.hpp>

namespace cg::execution
{
	// ================================================================
	// 效果结算后仍待执行的动作
	//
	// 脚本可在结算中等待玩家选择,涉及流程窗口的操作交给flow,
	// 统一放进这个队列,由流程层在该环结算后逐个处理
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
		// 是否是可选的
		bool optional;
		// 可选的表示形式
		utility::EnumMask<domain::Position> positions;
		// 候选卡(效果已按自己的条件筛好)
		Group candidates;
	};

	// 来源关联由处理待办的原链环提供,不在结算时重新建立
	class SynchroSummonRequestAction
	{
	public:
		domain::Player player;
	};

	// 连接目标在本环结算后选择,素材须包含原发动来源关联
	class LinkSummonRequestAction
	{
	public:
		domain::Player player;
	};

	// 只指定召唤玩家,没有必须作为素材的发动来源
	class XyzSummonRequestAction
	{
	public:
		domain::Player player;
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
				SynchroSummonRequestAction,
				LinkSummonRequestAction,
				XyzSummonRequestAction,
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
