#pragma once

#include <expected>
#include <random>
#include <span>

#include <cg/domain/field.hpp>

#include <cg/dsl/vocabulary.hpp>

#include <cg/execution/value.hpp>
#include <cg/execution/resolution.hpp>
#include <cg/execution/effect.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/card_state_resolver.hpp>

#include <cg/content/card_set.hpp>

namespace cg::state
{
	class State;
}

namespace cg::dsl
{
	// statement
	class ActionCall;
	class StatementList;

	// expression
	class Expression;
	class ExpressionList;
}

namespace cg::execution
{
	class Selector;

	// 解释表达式和语句,由内部原语函数处理具体查询和动作。
	// 当前仍提供发动、诱发收集、入链和结算入口。

	class Interpreter
	{
	public:
		//

	private:
		// 引用flow::Duel的state::State
		std::reference_wrapper<state::State> state_;
		// 引用flow::Duel的std::mt19937_64
		std::reference_wrapper<std::mt19937_64> random_;
		// 引用创建flow::Duel时指定的Selector
		std::reference_wrapper<Selector> selector_;

		// 当前用到的所有脚本
		content::CardSet card_set_;

		// 卡牌状态解析器
		CardStateResolver state_resolver_;

		[[nodiscard]] auto invoke(dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<Value>;

		// null-opt表示执行失败,RETURN逐层传到本段入口,不影响下一段或下一环
		[[nodiscard]] auto execute_action(const dsl::ActionCall& call, Context& context) const noexcept -> std::optional<StatementResult>;
		// null-opt表示执行失败,RETURN逐层传到本段入口,不影响下一段或下一环
		[[nodiscard]] auto execute_statements(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<StatementResult>;

		// 试判与实付使用同一套代价和取对象语句,由 context.mode 区分
		[[nodiscard]] auto pay_and_target(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> ActivationCheck;

	public:
		explicit Interpreter(state::State& state, std::mt19937_64& random, Selector& selector, content::CardSet cards) noexcept;

		// 当前脚本快照
		[[nodiscard]] auto card_set() const noexcept -> const content::CardSet&;

		// ================================================================
		// 执行入口(flow 层)
		// ================================================================

		// ============================
		// 对局状态读取
		// ============================

		// 有效值(印刷值 + 静态修饰)解析器
		[[nodiscard]] auto state_resolver() const noexcept -> const CardStateResolver&;

		// ============================
		// 求值(供 flow 层读取脚本中的表达式/语句)
		// ============================

		[[nodiscard]] auto evaluate_list(const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<std::vector<Value>>;

		// flow 侧读取 procedure 的标量条件(如仪式等级)
		[[nodiscard]] auto evaluate(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<Value>;

		[[nodiscard]] auto evaluate_scoped(const dsl::Expression& expression, state::reference_slot_type element, Context& context) const noexcept -> std::optional<Value>;

		// 执行一段语句(如cost/target/effect),返回null-opt表示执行失败
		// - 正常执行包括提前停止和决胜,调用方通过Resolution::losers判断是否决胜
		[[nodiscard]] auto execute(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<Resolution>;

		// 用当前上下文筛选候选卡;`$` 绑定候选(召唤素材等)
		[[nodiscard]] auto filter(const dsl::Expression& predicate, const Group& candidates, Context& context) const noexcept -> std::optional<Group>;

		// ============================
		// 触发与时点
		// ============================

		// 诱发效果和有指定时点的卡片发动共用事件源与时点条件
		[[nodiscard]] auto matches(const dsl::TriggerSpec& spec, Context& context) const noexcept -> bool;

		// 收集同一时点多个事件触发的全部效果
		// - 同一效果每批取首个匹配事件,不同批次分别保留到选择和入链
		[[nodiscard]] auto collect_triggered(std::span<const EventWindow> windows, domain::Player turn_player) const noexcept -> TriggeredEffectList;

		// 单窗口便捷重载:使用 context.event;flow 使用 span 版本
		[[nodiscard]] auto collect_triggered(const EventWindow& window, domain::Player turn_player) const noexcept -> TriggeredEffectList;

		// ============================
		// 判定(只读,不改状态)
		// ============================

		// 能否发动:条件成立 + 代价可支付 + 对象可选定
		// - 在 Context 副本上干跑三段,不消耗 Selector、不留下绑定
		// - INFEASIBLE 时给出拒绝理由;UNKNOWN 表示需要本地未知信息(投影执行)
		[[nodiscard]] auto can_activate(const dsl::ActivatedEffect& effect, const Context& context) const noexcept -> ActivationCheck;

		// ============================
		// 执行与连锁
		// ============================

		// 激活(condition → cost → target);不执行效果处理
		// - 通过只读判定后,实际支付代价并选取对象
		[[nodiscard]] auto activate(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> bool;
		// 主动发动与响应已在翻面/落场前检查条件,入链时只执行支付和取对象
		[[nodiscard]] auto commit_link(const dsl::ActivatedEffect& effect, ChainLink& link, Chain& chain) const noexcept -> ActivationCheck;

		// 逆序结算整条连锁,遇到执行失败或决胜时直接返回该环的结果
		[[nodiscard]] auto resolve(Chain& chain) const noexcept -> std::optional<Resolution>;

		// 两个整链入口都在退出前确认使用次数,提前终止时保留已成立的发动
		auto finish_uses(const Chain& chain, bool completed) const noexcept -> void;

		// 只处理已发动的效果体,不重新检查发动条件(如发动后卡组余量可能已改变)
		// - 被无效的环返回空败方集合,流程层确认未决胜后才执行待办动作并继续下一环
		[[nodiscard]] auto resolve_link(ChainLink& link) const noexcept -> std::optional<Resolution>;

		// 执行一张发动类效果:condition → cost → target → resolve
		[[nodiscard]] auto execute(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>;

		// 按已选顺序逐环追加诱发效果,错误时保留已经成立的前环
		[[nodiscard]] auto build_chain(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> std::expected<void, domain::RejectReason>;
	};
}
