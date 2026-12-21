#pragma once

#include <functional>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include <cg/dsl/special_summon_route.hpp>
#include <cg/dsl/vocabulary.hpp>

#include <cg/execution/frame.hpp>
#include <cg/execution/task.hpp>
#include <cg/execution/decision_driver.hpp>
#include <cg/execution/resolution.hpp>
#include <cg/execution/disclosure.hpp>

namespace cg::content
{
	class CardSet;
}

namespace cg::state
{
	class State;
}

namespace cg::dsl
{
	// statement
	class ActionCall;
	class StatementList;
	class SpecialSummonSpec;

	// expression
	class Expression;
	class ExpressionList;
}

namespace cg::execution
{
	namespace primitives
	{
		class Call;
	}

	class Context;
	class CardStateResolver;
	class EffectExecutor;

	// 解释表达式和语句,由原语处理具体查询和动作
	class Interpreter
	{
		friend EffectExecutor;

	public:
		//

	private:
		std::reference_wrapper<state::State> state_;
		std::reference_wrapper<std::mt19937_64> random_;

		std::reference_wrapper<const DecisionDriver> decisions_;
		std::reference_wrapper<DisclosureList> disclosures_;

		std::reference_wrapper<const content::CardSet> card_set_;
		std::reference_wrapper<const CardStateResolver> state_resolver_;

		// 迭代期间脚本可以再次写入绑定,循环体挂起前先取得本次遍历的全部元素
		[[nodiscard]] auto loop_cards(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<DeckSelection::value_type>;

		[[nodiscard]] auto prepare(dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<primitives::Call>;
		[[nodiscard]] auto invoke(dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context, StatementResult* result = nullptr) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto invoke_interactive(const dsl::ActionCall& call, Context& context) const noexcept -> Task<std::optional<Binding>>;
		// null-opt表示执行失败,RETURN逐层传到本段入口,不影响下一段或下一环
		[[nodiscard]] auto execute_statements(const dsl::StatementList& statements, Context& context) const noexcept -> Task<std::optional<StatementResult>>;

		[[nodiscard]] auto check_special_summon(const dsl::SpecialSummonSpec& spec, Context& context) const noexcept -> bool;

	public:
		Interpreter(
			state::State& state,
			std::mt19937_64& random,
			const DecisionDriver& decisions,
			const content::CardSet& cards,
			const CardStateResolver& resolver,
			DisclosureList& disclosures
		) noexcept;

		[[nodiscard]] auto evaluate_list(const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<std::vector<Value>>;

		// flow 侧读取 procedure 的标量条件(如仪式等级)
		[[nodiscard]] auto evaluate(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<Value>;

		[[nodiscard]] auto evaluate_scoped(const dsl::Expression& expression, state::reference_slot_type element, Context& context) const noexcept -> std::optional<Value>;

		// 仅投影一组独立的己方手牌要求,在过滤前核实声明范围
		[[nodiscard]] auto special_summon_selection(
			const dsl::SpecialSummonSpec& spec,
			domain::Player player,
			state::reference_slot_type source
		) const noexcept -> std::optional<CardSelectionOptions>;

		// 只读检查本次路线的来源、条件与声明输入
		// 全部合法后交回局部绑定,支付由调用方发起
		[[nodiscard]] auto bind_special_summon(
			const dsl::SpecialSummonRoute& route,
			domain::Player player,
			state::reference_slot_type source,
			std::span<const Group> inputs
		) const noexcept -> std::optional<Frame>;

		// 执行一段语句(如cost/target/effect),返回null-opt表示执行失败
		// - 正常执行包括提前停止和决胜,调用方通过Resolution::losers判断是否决胜
		[[nodiscard]] auto execute(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<Resolution>;

		// 用当前上下文筛选候选卡;`$` 绑定候选(召唤素材等)
		[[nodiscard]] auto filter(const dsl::Expression& predicate, const Group& candidates, Context& context) const noexcept -> std::optional<Group>;
	};
}
