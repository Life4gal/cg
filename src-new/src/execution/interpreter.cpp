#include <cg/execution/interpreter.hpp>

#include <algorithm>
#include <ranges>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/statement.hpp>
#include <cg/dsl/types.hpp>
#include <cg/dsl/vocabulary.hpp>
#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/primitive/handler.hpp>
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
		const auto* definition = card_set_.vocabulary().find(primitive);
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

	auto Interpreter::pay_and_target(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> ActivationCheck
	{
		if (!effect.cost.empty())
		{
			const auto mode = context.mode;
			if (mode == InvokeMode::EXECUTE)
			{
				context.mode = InvokeMode::PAY_COST;
			}

			const auto first = context.pending_events.size();
			const auto paid = execute_statements(effect.cost, context);
			context.mode = mode;

			// 代价和效果共用本环的事件列表
			// 标出本次支付的记录,链后按建链顺序取出
			for (auto& event: std::span{context.pending_events}.subspan(first))
			{
				event.stage = PendingEvent::Stage::ACTIVATION;
			}

			if (!paid)
			{
				return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::CANNOT_ACTIVATE};
			}
		}

		if (!effect.target.empty() && !execute_statements(effect.target, context))
		{
			return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::INVALID_TARGET};
		}

		return {.verdict = Feasibility::FEASIBLE, .reason = std::nullopt};
	}

	Interpreter::Interpreter(state::State& state, std::mt19937_64& random, Selector& selector, content::CardSet cards) noexcept
		: state_{state},
		  random_{random},
		  selector_{selector},
		  card_set_{std::move(cards)},
		  state_resolver_{*this, state_, card_set_}
	{
#ifndef NDEBUG
		for (const auto& definition: card_set_.vocabulary().definitions())
		{
			if (definition.kind == dsl::PrimitiveKind::STATIC)
			{
				continue;
			}

			LIBASSERT_DEBUG_ASSERT(primitives::find_handler(definition.primitive) != nullptr, "原语缺少处理器", definition.name);
		}
#endif
	}

	auto Interpreter::card_set() const noexcept -> const content::CardSet&
	{
		return card_set_;
	}

	auto Interpreter::state_resolver() const noexcept -> const CardStateResolver&
	{
		return state_resolver_;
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
		// 本环开始处理时逐张排除已失去关联的对象。之后脚本仍能检查刚由本环送墓的实例。
		for (auto& value: context.frame.bindings | std::views::values)
		{
			if (const auto* targets = std::get_if<Targets>(&value))
			{
				value = targets->related();
			}
		}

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

	auto Interpreter::matches(const dsl::TriggerSpec& spec, Context& context) const noexcept -> bool
	{
		if (!context.event.has_value())
		{
			return false;
		}

		if (!std::ranges::contains(spec.sources, context.event->source))
		{
			return false;
		}

		if (spec.condition.has_value())
		{
			const auto value = evaluate(*spec.condition, context);
			if (!value.has_value())
			{
				return false;
			}

			if (const auto condition = std::get_if<Boolean>(&*value);
				condition == nullptr || !static_cast<bool>(*condition))
			{
				return false;
			}
		}

		return true;
	}

	auto Interpreter::collect_triggered(const std::span<const EventWindow> windows, const domain::Player turn_player) const noexcept -> TriggeredEffectList
	{
		const state::Query query{state_};

		TriggeredEffectList result{};
		for (const auto instance: query.instances())
		{
			const auto code = instance.get().code();
			LIBASSERT_DEBUG_ASSERT(code.has_value());
			if (!code.has_value())
			{
				// 里侧?
				continue;
			}

			const auto* script = card_set_.find_script(*code);
			if (script == nullptr)
			{
				continue;
			}

			const auto zone = state::zone_of(instance);

			// 卡组/额外卡组中的卡不会发动效果
			if (zone == domain::Zone::DECK || zone == domain::Zone::EXTRA_DECK || zone == domain::Zone::NOT_EXIST)
			{
				continue;
			}

			// 不能发动效果:不收集(与"效果无效"是两回事:后者仍会触发,只是结算为空)
			if (query.cannot_activate_effects(instance.get()))
			{
				continue;
			}

			for (const auto& effect: script->effects)
			{
				const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);
				if (activated == nullptr)
				{
					continue;
				}

				const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
				if (trigger == nullptr)
				{
					continue;
				}

				// 次数已用完的效果不再触发(与主动发动走同一条次数规则)
				if (!query.can_use(instance, effect))
				{
					continue;
				}

				// 未声明区域 = 默认只在场上;声明了才允许别的区域(手牌/墓地等)
				constexpr utility::EnumMask field_zones
				{
						domain::Zone::MONSTER,
						domain::Zone::EXTRA_MONSTER,
						domain::Zone::SPELL_TRAP,
						domain::Zone::FIELD_SPELL,
				};

				const auto on_field = field_zones.contains(zone);

				if (activated->activation_zones.empty() ? !on_field : !activated->activation_zones.contains(zone))
				{
					continue;
				}

				// 里侧的卡不能发动效果(翻转触发在翻面之后才收集)
				if (on_field && state::is_face_down(instance))
				{
					continue;
				}

				// 同批的多个事件只取首个匹配项
				// 不同批次保留各自的载荷,次数在实际入链时复查
				bool matched = false;
				for (const auto& window: windows)
				{
					if (!window.same_batch)
					{
						matched = false;
					}
					if (matched || (trigger->optional && trigger->spec.timing == dsl::TriggerTiming::WHEN && !window.current))
					{
						continue;
					}

					if (Context context{instance.get().controller(), instance, window};
						!matches(trigger->spec, context))
					{
						continue;
					}

					const TriggeredEffect triggered_effect
					{
							.controller = instance.get().controller(),
							.instance = state::CardRelation{instance},
							.effect = std::ref(effect),
							.trigger = std::ref(*trigger),
							.window = window,
					};

					result.push_back(triggered_effect);
					matched = true;
				}
			}
		}

		// SEGOC:必发优先;同组内回合玩家优先
		std::ranges::stable_sort(
			result,
			[&](const TriggeredEffect& lhs, const TriggeredEffect& rhs) noexcept -> bool
			{
				const std::tuple<int, int> lhs_priority{!lhs.trigger.get().optional ? 0 : 1, lhs.controller == turn_player ? 0 : 1};
				const std::tuple<int, int> rhs_priority{!rhs.trigger.get().optional ? 0 : 1, rhs.controller == turn_player ? 0 : 1};

				return lhs_priority < rhs_priority;
			}
		);

		return result;
	}

	auto Interpreter::collect_triggered(const EventWindow& window, const domain::Player turn_player) const noexcept -> TriggeredEffectList
	{
		return collect_triggered({&window, 1}, turn_player);
	}

	auto Interpreter::can_activate(const dsl::ActivatedEffect& effect, const Context& context) const noexcept -> ActivationCheck
	{
		// 判定保留发动前的局面,真实支付后重新收集对象。
		auto scratch = context;
		scratch.mode = InvokeMode::DRY_RUN;

		if (const auto* activation = std::get_if<dsl::CardActivation>(&effect.activation);
			activation != nullptr && activation->timing.has_value())
		{
			const auto& timing = *activation->timing;
			if (!scratch.event || (!scratch.event->current && timing.timing == dsl::TriggerTiming::WHEN) || !matches(timing, scratch))
			{
				return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::WRONG_PHASE};
			}
		}

		if (effect.condition.has_value())
		{
			const auto value = evaluate(*effect.condition, scratch);
			const auto* condition = value ? std::get_if<Boolean>(&*value) : nullptr;
			if (condition == nullptr)
			{
				return {.verdict = Feasibility::UNKNOWN, .reason = std::nullopt};
			}
			if (!*condition)
			{
				return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::CANNOT_ACTIVATE};
			}
		}

		return pay_and_target(effect, scratch);
	}

	auto Interpreter::activate(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> bool
	{
		return can_activate(effect, context).feasible() && pay_and_target(effect, context).feasible();
	}

	auto Interpreter::commit_link(const dsl::ActivatedEffect& effect, ChainLink& link, Chain& chain) const noexcept -> ActivationCheck
	{
		auto& context = link.context();
		context.chain = {.chain = chain, .link_index = chain.size()};

		const auto activated = pay_and_target(effect, context);
		context.chain.reset();

		return activated;
	}

	auto Interpreter::resolve(Chain& chain) const noexcept -> std::optional<Resolution>
	{
		chain.build();
		for (auto& link: chain | std::views::reverse)
		{
			if (const auto resolved = resolve_link(link);
				!resolved || !resolved->losers.empty())
			{
				finish_uses(chain, false);
				return resolved;
			}
		}

		finish_uses(chain, true);
		return Resolution{};
	}

	auto Interpreter::finish_uses(const Chain& chain, const bool completed) const noexcept -> void
	{
		// 新环先确认,若来源在两次发动间翻里侧,旧环不能撤销新周期的使用
		for (state::Modify modify{state_}; const auto& link: chain | std::views::reverse)
		{
			const auto* definition = card_set_.find_effect(link.effect_ref());
			if (definition == nullptr || !definition->usage || definition->usage->verb == dsl::RestrictionVerb::USE)
			{
				continue;
			}

			const auto revoke = completed && (link.activation_negated() || (definition->usage->verb == dsl::RestrictionVerb::APPLY && link.effect_negated()));
			if (revoke || definition->usage->kind.contains(dsl::UsageKind::ONCE_PER_CARD))
			{
				modify.finish_use(modify.acquire(link.source()), link.controller(), *definition, revoke);
			}
		}
	}

	auto Interpreter::resolve_link(ChainLink& link) const noexcept -> std::optional<Resolution>
	{
		// 发动无效 → 不结算;效果无效 → 结算但什么也不做
		if (link.activation_negated() || link.effect_negated())
		{
			return Resolution{};
		}

		const auto* effect = card_set_.find_effect(link.effect_ref());
		const auto* activated = effect != nullptr ? std::get_if<dsl::ActivatedEffect>(&effect->body) : nullptr;
		if (activated == nullptr)
		{
			// 合法的空处理仍有 ActivatedEffect 定义,引用损坏交由流程层报告具体链环
			return std::nullopt;
		}

		// 重新入场后施加的无效不追溯到原来的链环
		if (const state::Query query{state_};
			link.source_relation().related() && !effect->properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT) && query.effects_negated(link.source())
		)
		{
			return Resolution{};
		}

		return execute(activated->effect, link.context());
	}

	auto Interpreter::execute(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>
	{
		if (!activate(effect, context))
		{
			return std::nullopt;
		}

		return execute(effect.effect, context);
	}

	auto Interpreter::build_chain(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> std::expected<void, domain::RejectReason>
	{
		const state::Query query{state_};
		for (const auto& entry: triggered)
		{
			const auto instance = entry.instance.card();
			const auto code = instance.get().code();
			const auto& effect = entry.effect.get();
			const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);

			if (!code || activated == nullptr)
			{
				return std::unexpected{domain::RejectReason::INVALID_TARGET};
			}

			// 选择诱发顺序后,前一环支付的资源和使用的次数可能使后续效果无法发动
			if (!entry.instance.related() ||
			    (state::is_field_zone(instance) && state::is_face_down(instance)) ||
			    !query.can_use(instance, effect) || query.cannot_activate_effects(instance))
			{
				continue;
			}

			Context context{entry.controller, instance, entry.window};
			context.chain = {.chain = chain, .link_index = chain.size()};

			const auto check = can_activate(*activated, context);
			if (check.rejected())
			{
				continue;
			}
			if (!check.feasible())
			{
				return std::unexpected{domain::RejectReason::CANNOT_ACTIVATE};
			}

			ChainLink link{entry.controller, domain::EffectSpeed::NORMAL, instance, {.code = *code, .index = effect.index}, std::move(context)};
			if (const auto result = commit_link(*activated, link, chain);
				!result.feasible())
			{
				return std::unexpected{result.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE)};
			}

			chain.push_back(std::move(link));
			if (effect.usage)
			{
				state::Modify modify{state_};

				modify.record_use(chain.back().source_relation(), entry.controller, effect);
			}
		}
		return {};
	}
}
