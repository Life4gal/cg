#include <cg/execution/interpreter.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/statement.hpp>
#include <cg/dsl/vocabulary.hpp>
#include <cg/state/query.hpp>
#include <cg/state/state.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/handler.hpp>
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

	auto Interpreter::loop_cards(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<DeckSelection::value_type>
	{
		if (const auto* selection = std::get_if<DeckSelection>(context.frame.find(expression)))
		{
			return selection->cards();
		}

		const auto value = evaluate(expression, context);
		if (!value.has_value())
		{
			return std::nullopt;
		}

		const auto* group = std::get_if<Group>(&*value);
		if (group == nullptr)
		{
			return std::nullopt;
		}

		return DeckSelection::value_type{group->begin(), group->end()};
	}

	auto Interpreter::prepare(const dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<primitives::Call>
	{
		const auto* definition = card_set_.get().vocabulary().find(primitive);
		if (definition == nullptr)
		{
			return std::nullopt;
		}

		primitives::Call call
		{
				.state = state_,
				.random = random_,
				.decisions = decisions_,
				.disclosures = disclosures_,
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

		return call;
	}

	auto Interpreter::invoke(const dsl::Primitive primitive, const dsl::ExpressionList& expressions, Context& context, StatementResult* result) const noexcept -> std::optional<Value>
	{
		// 表达式和普通动作始终同步求值
		// 仅选择、特殊召唤和仪式召唤需要保留实参
		const auto handler = primitives::find_handler(primitive);
		const auto action = result ? primitives::find_action_handler(primitive) : nullptr;
		if (!handler && !action)
		{
			return std::nullopt;
		}

#ifndef NDEBUG
		const auto dry_run_before = context.mode == InvokeMode::DRY_RUN ? state_.get().hash() : std::uint64_t{0};
#endif

		const auto call = prepare(primitive, expressions, context);
		if (!call)
		{
			return std::nullopt;
		}
		auto value = action ? action(*call, context, *result) : handler(*call, context);

#ifndef NDEBUG
		if (context.mode == InvokeMode::DRY_RUN)
		{
			LIBASSERT_DEBUG_ASSERT(state_.get().hash() == dry_run_before, "dry-run primitive modified state", primitive);
		}
#endif

		return value;
	}

	auto Interpreter::invoke_interactive(const dsl::ActionCall& call, Context& context) const noexcept -> Task<std::optional<Binding>>
	{
#ifndef NDEBUG
		const auto dry_run_before = context.mode == InvokeMode::DRY_RUN ? state_.get().hash() : std::uint64_t{0};
#endif

		const auto prepared = prepare(call.primitive, call.args, context);
		if (!prepared)
		{
			co_return std::nullopt;
		}

		const auto handler = primitives::find_interactive_handler(call.primitive);
		auto value = co_await handler(*prepared, context);

#ifndef NDEBUG
		if (context.mode == InvokeMode::DRY_RUN)
		{
			LIBASSERT_DEBUG_ASSERT(state_.get().hash() == dry_run_before, "dry-run primitive modified state", call.primitive);
		}
#endif

		if (value && call.binding)
		{
			if (auto* group = std::get_if<Group>(&*value))
			{
				co_return primitives::bind_selection(*prepared, context, std::move(*group));
			}
		}
		co_return std::move(value);
	}

	auto Interpreter::execute_statements(const dsl::StatementList& statements, Context& context) const noexcept -> Task<std::optional<StatementResult>>
	{
		StatementResult result{};
		for (const auto& statement: statements)
		{
			std::optional<StatementResult> next;
			if (const auto* action = std::get_if<dsl::ActionCall>(&statement))
			{
				const auto before = context.pending_events.size();
				auto& outcome = next.emplace();
				std::optional<Binding> binding;
				if (primitives::find_interactive_handler(action->primitive))
				{
					binding = co_await invoke_interactive(*action, context);
				}
				else
				{
					binding = invoke(action->primitive, action->args, context, &outcome);
				}
				if (!binding)
				{
					co_return std::nullopt;
				}
				context.pending_events.group_from(before, action->conjunction);
				if (outcome.flow == StatementFlow::CONTINUE && action->binding)
				{
					context.frame.bindings.insert_or_assign(*action->binding, *std::move(binding));
				}
			}
			else if (const auto* loop = std::get_if<dsl::ForEach>(&statement))
			{
				const auto cards = loop_cards(loop->group, context);
				if (!cards)
				{
					co_return std::nullopt;
				}

				for (const auto& card: *cards)
				{
					context.frame.bindings.insert_or_assign(loop->binding, card);
					const auto iteration = co_await execute_statements(loop->body, context);
					if (!iteration || !result.append(*iteration))
					{
						co_return std::nullopt;
					}
					if (result.flow == StatementFlow::RETURN)
					{
						co_return result;
					}
				}
				continue;
			}
			else
			{
				const auto* guard = std::get_if<dsl::Guard>(&statement);
				const auto value = evaluate(guard ? guard->condition : std::get<dsl::If>(statement).condition, context);
				const auto* condition = value ? std::get_if<Boolean>(&*value) : nullptr;
				if (!condition)
				{
					co_return std::nullopt;
				}
				if (guard)
				{
					next.emplace(*condition ? StatementFlow::CONTINUE : StatementFlow::RETURN, Resolution{});
				}
				else
				{
					const auto& selection = std::get<dsl::If>(statement);
					next = co_await execute_statements(*condition ? selection.then_body : selection.else_body, context);
				}
			}

			if (!next || !result.append(*next))
			{
				co_return std::nullopt;
			}
			if (result.flow == StatementFlow::RETURN)
			{
				co_return result;
			}
		}

		co_return result;
	}

	auto Interpreter::check_special_summon(const dsl::SpecialSummonSpec& spec, Context& context) const noexcept -> bool
	{
		const state::Query query{state_};

		if (const auto zone = state::zone_of(context.source.get());
			!spec.source_zones.contains(zone) ||
			!std::ranges::contains(query.collect_zone_card(context.controller, zone), context.source))
		{
			return false;
		}

		context.mode = InvokeMode::DRY_RUN;
		if (!spec.condition)
		{
			return true;
		}

		const auto condition = evaluate(*spec.condition, context);
		if (!condition.has_value())
		{
			return false;
		}

		const auto* result = std::get_if<Boolean>(&*condition);
		return result && *result;
	}

	Interpreter::Interpreter(
		state::State& state,
		std::mt19937_64& random,
		const DecisionDriver& decisions,
		const content::CardSet& cards,
		const CardStateResolver& resolver,
		DisclosureList& disclosures
	) noexcept
		: state_{state},
		  random_{random},
		  decisions_{decisions},
		  disclosures_{disclosures},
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

			LIBASSERT_DEBUG_ASSERT(
				primitives::find_handler(definition.primitive) != nullptr ||
				primitives::find_action_handler(definition.primitive) != nullptr ||
				primitives::find_interactive_handler(definition.primitive) != nullptr,
				"原语缺少处理器",
				definition.name
			);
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
						const auto* entry = context.frame.find(binding.id);
						return entry ? std::optional{entry->value()} : std::nullopt;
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

	auto Interpreter::special_summon_selection(
		const dsl::SpecialSummonSpec& spec,
		const domain::Player player,
		const state::reference_slot_type source
	) const noexcept -> std::optional<CardSelectionOptions>
	{
		Context context{player, source};
		if (spec.inputs.size() != 1 || !check_special_summon(spec, context))
		{
			return std::nullopt;
		}

		const auto call = prepare(dsl::Primitive::PICK_COST, spec.inputs.front().cards, context);
		if (!call)
		{
			return std::nullopt;
		}

		const auto* players = call->argument<EnumMask>(0);
		const auto* zones = call->argument<EnumMask>(1);
		if (players == nullptr || zones == nullptr)
		{
			return std::nullopt;
		}

		const auto players_mask = primitives::to_enum_mask<domain::PlayerSelector>(*players);
		const auto zones_mask = primitives::to_enum_mask<domain::Zone>(*zones);
		if (
			players_mask != utility::EnumMask{domain::PlayerSelector::SELF} ||
			zones_mask != utility::EnumMask{domain::Zone::HAND}
		)
		{
			return std::nullopt;
		}

		return primitives::selection_options(*call, context);
	}

	auto Interpreter::bind_special_summon(
		const dsl::SpecialSummonRoute& route,
		const domain::Player player,
		const state::reference_slot_type source,
		const std::span<const Group> inputs
	) const noexcept -> std::optional<Frame>
	{
		const auto code = source.get().code();
		if (!code.has_value())
		{
			return std::nullopt;
		}

		const auto* script = card_set_.get().find_script(*code);
		if (script == nullptr)
		{
			return std::nullopt;
		}

		const auto* spec = script->find_special_summon(route);
		if (!spec || inputs.size() != spec->inputs.size())
		{
			return std::nullopt;
		}

		Context context{player, source};
		if (!check_special_summon(*spec, context))
		{
			return std::nullopt;
		}

		for (const auto [index, input]: spec->inputs | std::views::enumerate)
		{
			const auto call = prepare(dsl::Primitive::PICK_COST, input.cards, context);
			const auto& selected = inputs[index];
			if (!call || !primitives::accepts_selection(*call, context, selected))
			{
				return std::nullopt;
			}

			context.frame.bindings.emplace(input.binding, Value{selected});
		}

		return std::move(context.frame);
	}

	auto Interpreter::execute(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<Resolution>
	{
		const auto result = decisions_.get().run(execute_statements(statements, context));
		return result ? std::optional{result->resolution} : std::nullopt;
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
