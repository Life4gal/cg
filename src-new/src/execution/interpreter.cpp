#include <cg/execution/interpreter.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/statement.hpp>
#include <cg/dsl/vocabulary.hpp>
#include <cg/state/state.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/primitive/handler.hpp>
#include <cg/content/card_set.hpp>
#include <cg/content/vocabulary.hpp>

#include <libassert/assert.hpp>

namespace cg::execution
{
	namespace
	{
		[[nodiscard]] auto integer_compare(const dsl::CompareOperator op, const Integer lhs, const Integer rhs) noexcept -> bool
		{
			switch (op)
			{
				case dsl::CompareOperator::EQUAL:
				{
					return lhs == rhs;
				}
				case dsl::CompareOperator::NOT_EQUAL:
				{
					return lhs != rhs;
				}
				case dsl::CompareOperator::LESS_THAN:
				{
					return lhs < rhs;
				}
				case dsl::CompareOperator::LESS_EQUAL:
				{
					return lhs <= rhs;
				}
				case dsl::CompareOperator::GREATER_THAN:
				{
					return lhs > rhs;
				}
				case dsl::CompareOperator::GREATER_EQUAL:
				{
					return lhs >= rhs;
				}
			}

			return false;
		}

		[[nodiscard]] auto integer_arithmetic(const dsl::ArithmeticOperator op, const Integer lhs, const Integer rhs) noexcept -> std::optional<Integer::value_type>
		{
			switch (op)
			{
				case dsl::ArithmeticOperator::ADD:
				{
					return lhs + rhs;
				}
				case dsl::ArithmeticOperator::SUB:
				{
					return lhs - rhs;
				}
				case dsl::ArithmeticOperator::MUL:
				{
					return lhs * rhs;
				}
				case dsl::ArithmeticOperator::DIV:
				{
					if (rhs == 0)
					{
						return std::nullopt;
					}
					return lhs / rhs;
				}
				case dsl::ArithmeticOperator::MIN:
				{
					return std::ranges::min(lhs, rhs);
				}
				case dsl::ArithmeticOperator::MAX:
				{
					return std::ranges::max(lhs, rhs);
				}
			}

			return std::nullopt;
		}
	}

	auto StatementResult::append(const StatementResult& next) noexcept -> bool
	{
		// 后续普通语句和Guard的正常返回都不能抹去此前的抽卡不足
		if (!next.resolution.losers.empty())
		{
			// 尚无混合败因的裁定,不能按语句先后覆盖已有结果
			if (!resolution.losers.empty() && resolution.reason != next.resolution.reason)
			{
				return false;
			}

			resolution.reason = next.resolution.reason;
			resolution.losers.unite_with(next.resolution.losers);
		}

		flow = next.flow;
		return true;
	}

	auto Interpreter::invoke(const dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<Value>
	{
		const auto* definition = card_set_.get().vocabulary().find(primitive);
		const auto handler = primitives::find_handler(primitive);
		if (definition == nullptr || handler == nullptr)
		{
			return std::nullopt;
		}

		// 试算允许嵌套求值,整个调用结束时对局状态应保持不变。
#ifndef NDEBUG
		const auto dry_run_before = context.mode == InvokeMode::DRY_RUN ? state_.get().hash() : std::uint64_t{0};
#endif

		primitives::Call call
		{
				.state = state_,
				.random = random_,
				.selector = selector_,
				.card_set = card_set_,
				.card_state_resolver = state_resolver_,
				.interpreter = *this,
				.primitive = primitive,
				.expressions = expressions,
				.arguments = {},
		};
		call.arguments.reserve(expressions.size());

		for (std::size_t index = 0; index < expressions.size(); ++index)
		{
			// 作用域参数由原语按候选逐个求值,后续普通参数仍按原位置求值
			if (index < definition->params.size() && std::holds_alternative<dsl::ParamDefinition::Scoped>(definition->params[index].kind))
			{
				call.arguments.push_back(std::nullopt);
				continue;
			}

			auto value = evaluate(expressions[index], context);
			if (!value.has_value())
			{
				return std::nullopt;
			}

			call.arguments.push_back(std::move(value));
		}

		auto value = handler(call, context);

#ifndef NDEBUG
		if (context.mode == InvokeMode::DRY_RUN)
		{
			LIBASSERT_DEBUG_ASSERT(state_.get().hash() == dry_run_before, "dry-run primitive modified state", definition->name);
		}
#endif

		return value;
	}

	auto Interpreter::execute_action(const dsl::ActionCall& call, Context& context) const noexcept -> std::optional<StatementResult>
	{
		auto& events = context.pending_events;
		const auto before = events.size();
		auto value = invoke(call.primitive, call.args, context);

		if (!value.has_value())
		{
			return std::nullopt;
		}

		// 一次动作可产生多条记录,同一效果只对这批记录触发一次
		events.group_from(before);

		// 只有执行到标有连接词的动作才划分时点
		// 抽卡后再加攻即使没有新增事件,也会错过抽卡时点
		if (call.conjunction == dsl::Conjunction::THEN || call.conjunction == dsl::Conjunction::ALSO_AFTER_THAT)
		{
			events.break_effect(before);
		}
		else if (
			call.conjunction != dsl::Conjunction::NONE &&
			before != 0 &&
			before < events.size() &&
			events[before - 1].stage == PendingEvent::Stage::CURRENT
		)
		{
			// 同时处理时,把本次动作的第一条记录接入前一批,不跨越代价或已结束的时点
			events[before].same_batch = true;
		}

		const auto result = primitives::finish_action(call, *value, state_, context);
		if (result.flow == StatementFlow::CONTINUE && call.binding.has_value())
		{
			context.frame.bindings.insert_or_assign(*call.binding, *std::move(value));
		}

		return result;
	}

	auto Interpreter::execute_statements(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<StatementResult>
	{
		StatementResult result{};
		for (const auto& statement: statements)
		{
			const auto next = std::visit(
				utility::Overloaded
				{
						[&](const dsl::ActionCall& call) noexcept -> std::optional<StatementResult>
						{
							return execute_action(call, context);
						},
						[&](const dsl::Guard& guard) noexcept -> std::optional<StatementResult>
						{
							const auto value = evaluate(guard.condition, context);
							if (!value.has_value())
							{
								return std::nullopt;
							}

							const auto* condition = std::get_if<Boolean>(&*value);
							if (condition == nullptr)
							{
								return std::nullopt;
							}

							return StatementResult{*condition ? StatementFlow::CONTINUE : StatementFlow::RETURN, {}};
						},
						[&](const dsl::If& selection) noexcept -> std::optional<StatementResult>
						{
							const auto value = evaluate(selection.condition, context);
							if (!value.has_value())
							{
								return std::nullopt;
							}

							const auto* condition = std::get_if<Boolean>(&*value);
							if (condition == nullptr)
							{
								return std::nullopt;
							}

							const auto& branch = *condition ? selection.then_body : selection.else_body;
							return execute_statements(branch, context);
						},
						[&](const dsl::ForEach& for_each) noexcept -> std::optional<StatementResult>
						{
							const auto value = evaluate(for_each.group, context);
							if (!value.has_value())
							{
								return std::nullopt;
							}

							const auto* group = std::get_if<Group>(&*value);
							if (group == nullptr)
							{
								return std::nullopt;
							}

							StatementResult loop{StatementFlow::CONTINUE, {}};
							for (const auto card: *group)
							{
								context.frame.bindings.insert_or_assign(for_each.binding, Card{card});
								if (const auto iteration = execute_statements(for_each.body, context);
									!iteration || !loop.append(*iteration))
								{
									return std::nullopt;
								}

								if (loop.flow == StatementFlow::RETURN)
								{
									return loop;
								}
							}

							return loop;
						},
				},
				statement
			);

			if (!next || !result.append(*next))
			{
				return std::nullopt;
			}

			if (result.flow == StatementFlow::RETURN)
			{
				return result;
			}
		}

		return result;
	}

	Interpreter::Interpreter(
		state::State& state,
		std::mt19937_64& random,
		Selector& selector,
		const content::CardSet& cards,
		const CardStateResolver& resolver
	) noexcept
		: state_{state},
		  random_{random},
		  selector_{selector},
		  card_set_{cards},
		  state_resolver_{resolver}
	{
#ifndef NDEBUG
		for (const auto& definition: card_set_.get().vocabulary().definitions())
		{
			if (definition.kind == dsl::PrimitiveKind::STATIC)
			{
				continue;
			}

			LIBASSERT_DEBUG_ASSERT(primitives::find_handler(definition.primitive) != nullptr, "原语缺少处理器", definition.name);
		}
#endif
	}

	auto Interpreter::evaluate_list(const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<std::vector<Value>>
	{
		std::vector<Value> values{};
		values.reserve(expressions.size());

		for (const auto& expression: expressions)
		{
			auto value = evaluate(expression, context);
			if (!value.has_value())
			{
				return std::nullopt;
			}

			values.emplace_back(*std::move(value));
		}

		return values;
	}

	auto Interpreter::evaluate(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<Value>
	{
		return std::visit(
			utility::Overloaded
			{
					[](const dsl::Literal& literal) noexcept -> std::optional<Value>
					{
						return std::visit(
							utility::Overloaded
							{
									[](const dsl::Literal::boolean_type boolean) noexcept -> Value
									{
										return {Boolean{boolean}};
									},
									[](const dsl::Literal::number_type number) noexcept -> Value
									{
										const auto value = static_cast<Integer::value_type>(number);

										return {Integer{value}};
									},
									[](const dsl::Literal::Symbol& symbol) noexcept -> Value
									{
										const auto value = static_cast<Integer::value_type>(symbol.value);

										return {Integer{value}};
									},
							},
							literal.value
						);
					},
					[](const dsl::EnumSetConstant& enums) noexcept -> std::optional<Value>
					{
						const auto value = static_cast<EnumMask::value_type>(enums.mask);

						return EnumMask{value};
					},
					[&](const dsl::BindingRef& binding) noexcept -> std::optional<Value>
					{
						const auto it = context.frame.bindings.find(binding.id);
						if (it == context.frame.bindings.end())
						{
							return std::nullopt;
						}

						if (const auto* targets = std::get_if<Targets>(&it->second))
						{
							return targets->related();
						}
						return it->second;
					},
					[&](const dsl::PrimitiveCall& call) noexcept -> std::optional<Value>
					{
						return invoke(call.primitive, call.args, context);
					},
					[&](const dsl::BooleanOperation& boolean) noexcept -> std::optional<Value>
					{
						if (boolean.op == dsl::BooleanOperator::NOT)
						{
							if (boolean.operands.size() != 1)
							{
								return std::nullopt;
							}

							const auto operand = evaluate(boolean.operands.front(), context);
							if (!operand.has_value())
							{
								return std::nullopt;
							}

							const auto value = std::get_if<Boolean>(&*operand);
							if (value == nullptr)
							{
								return std::nullopt;
							}

							return Boolean{!*value};
						}

						const auto is_and = boolean.op == dsl::BooleanOperator::AND;
						for (const auto& operand: boolean.operands)
						{
							// 逻辑运算短路, 避免对已排除的卡继续求值(例如非怪兽没有等级)
							const auto evaluated = evaluate(operand, context);
							if (!evaluated.has_value())
							{
								return std::nullopt;
							}

							const auto value = std::get_if<Boolean>(&*evaluated);
							if (value == nullptr)
							{
								return std::nullopt;
							}

							if (is_and && !*value)
							{
								return Boolean{false};
							}
							if (!is_and && *value)
							{
								return Boolean{true};
							}
						}

						return Boolean{is_and};
					},
					[&](const dsl::CompareOperation& compare) noexcept -> std::optional<Value>
					{
						const auto operands = evaluate_list(compare.operands, context);
						if (!operands.has_value() || operands->size() != 2)
						{
							return std::nullopt;
						}

						if (const auto* lhs_card = std::get_if<Card>(&operands->operator[](0));
							lhs_card != nullptr)
						{
							const auto* rhs_card = std::get_if<Card>(&operands->operator[](1));
							if (rhs_card == nullptr)
							{
								return std::nullopt;
							}

							const auto same = *lhs_card == *rhs_card;
							switch (compare.op)
							{
								case dsl::CompareOperator::EQUAL:
								{
									return Boolean{same};
								}
								case dsl::CompareOperator::NOT_EQUAL:
								{
									return Boolean{!same};
								}
								case dsl::CompareOperator::LESS_THAN:
								case dsl::CompareOperator::LESS_EQUAL:
								case dsl::CompareOperator::GREATER_THAN:
								case dsl::CompareOperator::GREATER_EQUAL:
								default: // NOLINT(clang-diagnostic-covered-switch-default)
								{
									return std::nullopt;
								}
							}
						}

						if (const auto* lhs_group = std::get_if<Group>(&operands->operator[](0));
							lhs_group != nullptr)
						{
							const auto* rhs_group = std::get_if<Group>(&operands->operator[](1));
							if (rhs_group == nullptr)
							{
								return std::nullopt;
							}

							// 组按集合比较:元素相同即可,与顺序无关
							const auto same =
									lhs_group->size() == rhs_group->size() &&
									std::ranges::is_permutation(*lhs_group, *rhs_group);

							switch (compare.op)
							{
								case dsl::CompareOperator::EQUAL:
								{
									return Boolean{same};
								}
								case dsl::CompareOperator::NOT_EQUAL:
								{
									return Boolean{!same};
								}
								case dsl::CompareOperator::LESS_THAN:
								case dsl::CompareOperator::LESS_EQUAL:
								case dsl::CompareOperator::GREATER_THAN:
								case dsl::CompareOperator::GREATER_EQUAL:
								default: // NOLINT(clang-diagnostic-covered-switch-default)
								{
									return std::nullopt;
								}
							}
						}

						const auto lhs = std::get_if<Integer>(&operands->operator[](0));
						const auto rhs = std::get_if<Integer>(&operands->operator[](1));
						if (lhs == nullptr || rhs == nullptr)
						{
							return std::nullopt;
						}

						return Boolean{integer_compare(compare.op, *lhs, *rhs)};
					},
					[&](const dsl::ArithmeticOperation& arithmetic) noexcept -> std::optional<Value>
					{
						const auto operands = evaluate_list(arithmetic.operands, context);
						if (!operands.has_value() || operands->size() != 2)
						{
							return std::nullopt;
						}

						const auto lhs = std::get_if<Integer>(&operands->operator[](0));
						const auto rhs = std::get_if<Integer>(&operands->operator[](1));
						if (lhs == nullptr || rhs == nullptr)
						{
							return std::nullopt;
						}

						const auto result = integer_arithmetic(arithmetic.op, *lhs, *rhs);
						if (!result.has_value())
						{
							return std::nullopt;
						}

						return Integer{*result};
					},
			},
			expression
		);
	}

	auto Interpreter::evaluate_scoped(const dsl::Expression& expression, const state::reference_slot_type element, Context& context) const noexcept -> std::optional<Value>
	{
		context.frame.element_scopes.push_back(element);

		auto value = evaluate(expression, context);

		context.frame.element_scopes.pop_back();

		return value;
	}

	auto Interpreter::execute(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<Resolution>
	{
		const auto result = execute_statements(statements, context);
		if (!result)
		{
			return std::nullopt;
		}

		return result->resolution;
	}

	auto Interpreter::filter(const dsl::Expression& predicate, const Group& candidates, Context& context) const noexcept -> std::optional<Group>
	{
		Group result{};
		result.reserve(candidates.size());

		for (const auto card: candidates)
		{
			auto value = evaluate_scoped(predicate, card, context);
			if (!value.has_value())
			{
				return std::nullopt;
			}

			const auto condition = std::get_if<Boolean>(&*value);
			if (condition == nullptr)
			{
				return std::nullopt;
			}

			if (*condition)
			{
				result.push_back(card);
			}
		}

		return result;
	}
}
