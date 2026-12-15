#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <cg/domain/player.hpp>

#include <cg/execution/event.hpp>
#include <cg/execution/action.hpp>
#include <cg/execution/frame.hpp>

namespace cg::execution
{
	class ChainLink;
	class Chain;

	// 求值模式
	enum class InvokeMode : std::uint8_t
	{
		// 实付代价时,移动原因记为COST
		PAY_COST,
		// 真实执行:会修改状态
		EXECUTE,
		// 干跑:只校验可行性,不修改状态;选择类原语不消耗外部决策
		DRY_RUN,
	};

	// 一个效果发动/结算(连锁link)的执行帧
	// - 基础帧:controller / source
	// - 求值帧:frame(绑定/作用域)
	// - 可选子上下文:event(触发时点)/chain(连锁结算位置)
	class Context
	{
	public:
		// 连锁位置
		// - 激活时:chain指向已有连锁,link_index = 追加位置(chain.size())
		// - 结算时:Chain::build 写入本环下标(0-based,0 = Chain Link 1)
		class ChainCursor
		{
		public:
			std::reference_wrapper<Chain> chain;
			// 激活时是追加位置(0-based);结算时是当前环下标(0-based)
			std::size_t link_index;
		};

		// 求值模式;判定时在上下文副本上置为 DRY_RUN
		InvokeMode mode;

		// 效果控制者
		domain::Player controller;
		// 效果来源卡
		state::reference_slot_type source;

		// 执行帧(绑定/作用域);仅执行层内部使用
		Frame frame;

		// 事件快照;condition / activation / resolution 均可查询 event_*
		std::optional<EventWindow> event;

		// 连锁位置;Duel在激活前设置,Interpreter::resolve在结算时覆盖为真实下标
		std::optional<ChainCursor> chain;

		// 本次执行产生的事件,流程层在结算后统一开时点
		PendingEventList pending_events;

		// 本次执行产生的"待执行动作",流程层在连锁结算后逐个开窗口
		PendingActionList pending_actions;

		Context(
			const domain::Player controller,
			const state::reference_slot_type source
		) noexcept
			: mode{InvokeMode::EXECUTE},
			  controller{controller},
			  source{source},
			  event{std::nullopt},
			  chain{std::nullopt} {}

		Context(
			const domain::Player controller,
			const state::reference_slot_type source,
			const EventWindow& event
		) noexcept
			: mode{InvokeMode::EXECUTE},
			  controller{controller},
			  source{source},
			  event{event},
			  chain{std::nullopt} {}

		Context(
			const domain::Player controller,
			const state::reference_slot_type source,
			const ChainCursor& chain
		) noexcept
			: mode{InvokeMode::EXECUTE},
			  controller{controller},
			  source{source},
			  event{std::nullopt},
			  chain{chain} {}

		// 检查是否存在连锁链,当前是发起者也算
		[[nodiscard]] auto has_chain() const noexcept -> bool;

		// 检查是否存在连锁链,当前必须连锁其他链环
		[[nodiscard]] auto has_linked_chain() const noexcept -> bool;

		// 从紧邻的上一环向前偏移(0 = 上一环,1 = 上两环),越界返回nullptr
		[[nodiscard]] auto previous_link(std::size_t offset = 0) const noexcept -> ChainLink*;
	};
}
