#pragma once

#include <span>

#include <cg/domain/player.hpp>

#include <cg/execution/effect.hpp>
#include <cg/execution/event.hpp>

#include <cg/flow/rejection.hpp>

namespace cg::execution
{
	class Interpreter;
	class Selector;
}

namespace cg::flow
{
	// 时点引擎:把"事件窗口"变成"结算完成的一次连锁"
	// - 每轮:收集触发 → SEGOC 决策(询问Selector) → 建链 → 逆序结算
	// - 结算产生的新事件会开启下一轮,直到没有事件
	// - 只做流程编排;触发是否匹配、代价能否支付由 execution 层判定
	class Timing
	{
	public:
		// 事件回流的实现保护
		constexpr static std::size_t max_rounds = 32;

	private:
		execution::Interpreter& interpreter_;
		execution::Selector& selector_;

		// 对整个触发列表做 SEGOC 决策:
		// 必发组按顺序全部发动(回合玩家优先);选发组由驱动挑选子集
		// - 返回空 = 驱动拒绝/决策非法
		[[nodiscard]] auto decide(
			const execution::TriggeredEffectList& triggered,
			domain::Player turn_player
		) const noexcept -> std::optional<execution::TriggeredEffectList>;

		// 询问一组候选(必发组必须全选且为合法排列)
		[[nodiscard]] auto choose(
			const execution::TriggeredEffectList& group,
			domain::Player player,
			bool optional
		) const noexcept -> std::optional<execution::TriggeredEffectList>;

	public:
		Timing(execution::Interpreter& interpreter, execution::Selector& selector) noexcept;

		Timing(const Timing&) noexcept = delete;
		auto operator=(const Timing&) noexcept -> Timing& = delete;
		Timing(Timing&&) noexcept = delete;
		auto operator=(Timing&&) noexcept -> Timing& = delete;

		~Timing() noexcept = default;

		// 打开一个时点并处理到底;windows可为空(直接返回成功)
		[[nodiscard]] auto open(std::span<const execution::EventWindow> windows, domain::Player turn_player) const noexcept -> result_type<>;
	};
}
