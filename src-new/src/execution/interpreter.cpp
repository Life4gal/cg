#include <cg/execution/interpreter.hpp>

#include <algorithm>
#include <ranges>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/statement.hpp>
#include <cg/dsl/types.hpp>
#include <cg/dsl/vocabulary.hpp>
#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/decision.hpp>
#include <cg/content/vocabulary.hpp>
#include <cg/content/state_registry.hpp>

#include <libassert/assert.hpp>

namespace cg::execution
{
	namespace
	{
		template<dsl::ValueClass Class>
		[[nodiscard]] auto as(const Value& value) noexcept -> const auto*
		{
			if constexpr (Class == dsl::ValueClass::VOID)
			{
				std::unreachable();
			}
			else if constexpr (Class == dsl::ValueClass::BOOL)
			{
				return std::get_if<Boolean>(&value);
			}
			else if constexpr (Class == dsl::ValueClass::INT)
			{
				return std::get_if<Integer>(&value);
			}
			else if constexpr (Class == dsl::ValueClass::CARD)
			{
				return std::get_if<Card>(&value);
			}
			else if constexpr (Class == dsl::ValueClass::GROUP)
			{
				return std::get_if<Group>(&value);
			}
			else if constexpr (Class == dsl::ValueClass::ENUM || Class == dsl::ValueClass::ENUM_SET)
			{
				return std::get_if<EnumMask>(&value);
			}
			else
			{
				std::unreachable();
			}
		}

		[[nodiscard]] auto argument(const Interpreter::argument_list_type& args, const std::size_t index) noexcept -> const Value*
		{
			if (index >= args.size() || !args[index].has_value())
			{
				return nullptr;
			}

			return &*args[index];
		}

		template<dsl::ValueClass Class>
		[[nodiscard]] auto as_argument(const Interpreter::argument_list_type& args, const std::size_t index) noexcept -> const auto*
		{
			const auto* value = argument(args, index);
			if (value == nullptr)
			{
				return static_cast<decltype(as<Class>(*value))>(nullptr);
			}

			return as<Class>(*value);
		}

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

		template<typename T>
		[[nodiscard]] auto to_enum_mask(const EnumMask mask) noexcept -> utility::EnumMask<T>
		{
			// read_enum_set_constant_expression应该保证dsl::EnumSetConstant::mask就是我们需要的值
			return utility::EnumMask<T>{static_cast<typename utility::EnumMask<T>::value_type>(mask)};
		}

		[[nodiscard]] auto immune_to_effect(const state::reference_slot_type card, const utility::EnumMask<domain::Protection> protections, const Context& context) noexcept -> bool
		{
			return
					protections.contains(domain::Protection::UNAFFECTED_BY_ACTIVATED) ||
					protections.contains(domain::Protection::UNAFFECTED_BY_EFFECTS) ||
					(card != context.source && protections.contains(domain::Protection::IMMUNE_TO_OTHER_EFFECTS)) ||
					(card.get().controller() != context.controller && protections.contains(domain::Protection::UNAFFECTED_BY_OPPONENT));
		}

		constexpr utility::EnumMask extra_deck_subtypes
		{
				domain::CardSubtype::FUSION,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::LINK,
		};

		// 发动条件、结算选卡和实际特殊召唤共用正规召唤经历的检查
		// 选卡前可能还要送墓场上的对象,此处不能提前要求有空位
		[[nodiscard]] auto satisfies_revive_limit(const CardStateResolver& resolver, const state::CardInstance& card) noexcept -> bool
		{
			constexpr auto restricted = extra_deck_subtypes.add(domain::CardSubtype::RITUAL).add(domain::CardSubtype::SPECIAL_SUMMON);
			return card.properly_summoned() || !resolver.contains_card_subtypes(card, restricted);
		}

		[[nodiscard]] auto move_reason(const Context& context) noexcept -> domain::Reason
		{
			return context.mode == InvokeMode::PAY_COST ? domain::Reason::COST : domain::Reason::EFFECT;
		}
	}

	auto Interpreter::StatementResult::append(const StatementResult& next) noexcept -> bool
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

	auto Interpreter::make_invoke_handlers() noexcept -> primitive_handlers_type
	{
		primitive_handlers_type handlers{};

		const auto write = [&handlers](const dsl::Primitive primitive, const primitive_handler_type handler) noexcept -> void
		{
			handlers[std::to_underlying(primitive)] = handler;
		};

		// ---------------- 谓词/查询 ----------------

		write(dsl::Primitive::IS_CODE, &Interpreter::is_code);
		write(dsl::Primitive::IS_CARD_TYPE, &Interpreter::is_card_type);
		write(dsl::Primitive::ORIGIN_IS_CARD_TYPE, &Interpreter::origin_is_card_type);
		write(dsl::Primitive::IS_CARD_SUBTYPE, &Interpreter::is_card_subtype);
		write(dsl::Primitive::ORIGIN_IS_CARD_SUBTYPE, &Interpreter::origin_is_card_subtype);
		write(dsl::Primitive::IS_ARCHETYPE, &Interpreter::is_archetype);
		write(dsl::Primitive::ORIGIN_IS_ARCHETYPE, &Interpreter::origin_is_archetype);
		write(dsl::Primitive::IS_ATTRIBUTE, &Interpreter::is_attribute);
		write(dsl::Primitive::ORIGIN_IS_ATTRIBUTE, &Interpreter::origin_is_attribute);
		write(dsl::Primitive::IS_RACE, &Interpreter::is_race);
		write(dsl::Primitive::ORIGIN_IS_RACE, &Interpreter::origin_is_race);
		write(dsl::Primitive::IS_LEVEL, &Interpreter::is_level);
		write(dsl::Primitive::ORIGIN_IS_LEVEL, &Interpreter::origin_is_level);
		write(dsl::Primitive::CAN_CHANGE_TO_FACE_DOWN, &Interpreter::can_change_to_face_down);
		write(dsl::Primitive::IS_IN_ZONE, &Interpreter::is_in_zone);
		write(dsl::Primitive::IS_FACE_UP, &Interpreter::is_face_up);
		write(dsl::Primitive::MEETS_REVIVE_LIMIT, &Interpreter::meets_revive_limit);
		write(dsl::Primitive::SENT_TO_GRAVEYARD_THIS_TURN, &Interpreter::sent_to_graveyard_this_turn);
		write(dsl::Primitive::SUMMONED_FROM_HAND, &Interpreter::summoned_from_hand);

		// ---------------- 区域查询(非取对象) ----------------
		write(dsl::Primitive::FIND_CARDS, &Interpreter::find_cards);
		write(dsl::Primitive::EXISTS_MATCHING, &Interpreter::exists_matching);
		write(dsl::Primitive::ATTACK, &Interpreter::attack);
		write(dsl::Primitive::DEFENSE, &Interpreter::defense);
		write(dsl::Primitive::ORIGIN_ATTACK, &Interpreter::origin_attack);
		write(dsl::Primitive::ORIGIN_DEFENSE, &Interpreter::origin_defense);
		write(dsl::Primitive::LEVEL, &Interpreter::level);
		write(dsl::Primitive::ORIGIN_LEVEL, &Interpreter::origin_level);
		write(dsl::Primitive::GROUP_SIZE, &Interpreter::group_size);
		write(dsl::Primitive::SOLE_CARD, &Interpreter::sole_card);
		write(dsl::Primitive::THIS_CARD, &Interpreter::this_card);
		write(dsl::Primitive::CANDIDATE_CARD, &Interpreter::candidate_card);
		write(dsl::Primitive::CHAIN_EXISTS, &Interpreter::chain_exists);
		write(dsl::Primitive::CHAIN_IS_CARD_ACTIVATION, &Interpreter::chain_is_card_activation);
		write(dsl::Primitive::EVENT_CARD, &Interpreter::event_card);
		write(dsl::Primitive::EVENT_CARDS, &Interpreter::event_cards);
		write(dsl::Primitive::EVENT_AMOUNT, &Interpreter::event_amount);
		write(dsl::Primitive::EVENT_PLAYER, &Interpreter::event_player);
		write(dsl::Primitive::EQUIPPED_CARD, &Interpreter::equipped_card);

		// ---------------- 选择 ----------------
		write(dsl::Primitive::PICK_COST, &Interpreter::pick);
		write(dsl::Primitive::PICK_TARGET, &Interpreter::pick);
		write(dsl::Primitive::PICK_RESOLUTION, &Interpreter::pick);

		// ---------------- 动作 ----------------
		write(dsl::Primitive::DESTROY, &Interpreter::destroy);
		write(dsl::Primitive::NEGATE_ACTIVATION, &Interpreter::negate_activation);
		write(dsl::Primitive::NEGATE_ACTIVATION_AND_DESTROY, &Interpreter::negate_activation_and_destroy);
		write(dsl::Primitive::NEGATE_SUMMON, &Interpreter::negate_summon);
		write(dsl::Primitive::CHANGE_ATTACK_TARGET, &Interpreter::change_attack_target);
		write(dsl::Primitive::NEGATE_ATTACK, &Interpreter::negate_attack);
		write(dsl::Primitive::NEGATE_EFFECT, &Interpreter::negate_effect);
		write(dsl::Primitive::NEGATE_EFFECT_AND_DESTROY, &Interpreter::negate_effect_and_destroy);
		write(dsl::Primitive::SPECIAL_SUMMON, &Interpreter::special_summon);
		write(dsl::Primitive::RITUAL_SUMMON, &Interpreter::ritual_summon);
		write(dsl::Primitive::DISCARD, &Interpreter::discard);
		write(dsl::Primitive::REVEAL, &Interpreter::reveal);
		write(dsl::Primitive::RELEASE, &Interpreter::release);
		write(dsl::Primitive::PAY_LIFE, &Interpreter::pay_life);
		write(dsl::Primitive::PAY_HALF_LIFE, &Interpreter::pay_half_life);
		write(dsl::Primitive::SEND_TO_GRAVEYARD, &Interpreter::send_to_graveyard);
		write(dsl::Primitive::RETURN_TO_DECK, &Interpreter::return_to_deck);
		write(dsl::Primitive::DRAW, &Interpreter::draw);
		write(dsl::Primitive::ADD_TO_HAND, &Interpreter::add_to_hand);
		write(dsl::Primitive::BANISH, &Interpreter::banish);
		write(dsl::Primitive::SET_STATE, &Interpreter::set_state);
		write(dsl::Primitive::SET_STATE_CARD, &Interpreter::set_state_card);
		write(dsl::Primitive::HAS_STATE, &Interpreter::has_state);
		write(dsl::Primitive::STATE, &Interpreter::state);
		write(dsl::Primitive::STATE_CARD, &Interpreter::state_card);
		write(dsl::Primitive::SET_PLAYER_STATE, &Interpreter::set_player_state);
		write(dsl::Primitive::HAS_PLAYER_STATE, &Interpreter::has_player_state);
		write(dsl::Primitive::PLAYER_STATE, &Interpreter::player_state);
		write(dsl::Primitive::GRANT_NUMERIC_PROPERTY, &Interpreter::grant_numeric_property);
		write(dsl::Primitive::NEGATE_EFFECTS, &Interpreter::negate_effects);
		write(dsl::Primitive::CANNOT_ACTIVATE_EFFECTS, &Interpreter::cannot_activate_effects);
		write(dsl::Primitive::CHANGE_POSITION, &Interpreter::change_position);
		write(dsl::Primitive::PREVENT_ATTACK_THIS_TURN, &Interpreter::prevent_attack_this_turn);
		write(dsl::Primitive::GRANT_NORMAL_SUMMON, &Interpreter::grant_normal_summon);
		write(dsl::Primitive::EFFECT_DAMAGE, &Interpreter::effect_damage);
		write(dsl::Primitive::RECOVER_LIFE, &Interpreter::recover_life);

		// ---------------- 静态修饰符 ----------------

		// CHANGE_NAME:静态修饰/查询,由解析器读取,没有执行处理器
		// CHANGE_NAME_TO_CODE:静态修饰/查询,由解析器读取,没有执行处理器
		// ADD_CARD_TYPE:静态修饰/查询,由解析器读取,没有执行处理器
		// ADD_CARD_SUBTYPE:静态修饰/查询,由解析器读取,没有执行处理器
		// REMOVE_CARD_SUBTYPE:静态修饰/查询,由解析器读取,没有执行处理器
		// ADD_ATTRIBUTE:静态修饰/查询,由解析器读取,没有执行处理器
		// CHANGE_LEVEL:静态修饰/查询,由解析器读取,没有执行处理器
		// ADD_NUMERIC_PROPERTY:静态修饰/查询,由解析器读取,没有执行处理器
		// ADD_PROTECTION:静态修饰/查询,由解析器读取,没有执行处理器
		// CAN_ATTACK_DIRECTLY:静态修饰,只作查询,无处理器

		// ---------------- 不存在(找不到名字代表的原语) ----------------

		return handlers;
	}

	auto Interpreter::players_of(const Context& context, const EnumMask mask) const noexcept -> std::vector<domain::Player>
	{
		std::ignore = this;

		const auto selectors = to_enum_mask<domain::PlayerSelector>(mask);

		std::vector<domain::Player> players{};
		if (selectors.contains(domain::PlayerSelector::SELF))
		{
			players.push_back(context.controller);
		}
		if (selectors.contains(domain::PlayerSelector::OPPONENT))
		{
			players.push_back(domain::opponent_of(context.controller));
		}

		// 事件玩家:事件窗口显式记录的关联玩家(如 BATTLE_DAMAGE 的受伤方)
		if (selectors.contains(domain::PlayerSelector::EVENT_PLAYER) &&
		    context.event.has_value() &&
		    context.event->payload.player.has_value())
		{
			players.push_back(*context.event->payload.player);
		}

		// 触发玩家:触发源卡当时的控制者;没有触发源卡时退回事件玩家
		if (selectors.contains(domain::PlayerSelector::TRIGGERING_PLAYER) &&
		    context.event.has_value())
		{
			if (const auto* card = context.event->payload.sole_card();
				card != nullptr)
			{
				players.push_back(card->controller());
			}
			else if (context.event->payload.player.has_value())
			{
				players.push_back(*context.event->payload.player);
			}
		}

		// TODO: REASON_PLAYER -- 需要"导致移动的玩家",当前 EventWindow 只记录原因枚举与效果引用,
		// 没有记录原因来源方;等流程层补齐该字段后再实现(不要用控制者猜测)

		// 多个 selector 可能指向同一玩家:去重,避免重复收集导致候选重复
		std::ranges::sort(players);
		const auto r = std::ranges::unique(players);
		players.erase(r.begin(), players.end());

		return players;
	}

	auto Interpreter::collect(const std::span<const domain::Player> players, const utility::EnumMask<domain::Zone> zones) const noexcept -> Group
	{
		const state::Query query{state_};

		Group result{};

		for (const auto player: players)
		{
			for (const auto& card: query.collect_zones_card(player, zones))
			{
				result.push_back(card);
			}
		}

		return result;
	}

	auto Interpreter::select(const Context& context, const Group& candidates, const std::size_t min, const std::size_t max) const noexcept -> std::optional<Group>
	{
		if (min > max || candidates.size() < min)
		{
			return std::nullopt;
		}

		if (max == 0 || candidates.empty())
		{
			return Group{};
		}

		// 干跑仅检查候选张数,不消耗玩家决策
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Group{candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(min)};
		}

		// 引擎不自动决策:必须由外部提供选择
		auto selected = selector_.get().select_cards(context.controller, candidates, min, max);
		if (selected.size() < min || selected.size() > max)
		{
			return std::nullopt;
		}

		Group result{};
		result.reserve(selected.size());
		for (const auto card: selected)
		{
			if (!std::ranges::contains(candidates, card) || std::ranges::contains(result, card))
			{
				return std::nullopt;
			}

			result.push_back(card);
		}

		return result;
	}

	auto Interpreter::candidates_for(const dsl::PrimitiveCall& call, const argument_list_type& args, const std::size_t filter_index, Context& context) const noexcept -> std::optional<Group>
	{
		const auto* players = as_argument<dsl::ValueClass::ENUM_SET>(args, 0);
		const auto* zones = as_argument<dsl::ValueClass::ENUM_SET>(args, 1);
		if (players == nullptr || zones == nullptr)
		{
			return std::nullopt;
		}

		auto cards = collect(players_of(context, *players), to_enum_mask<domain::Zone>(*zones));
		if (call.args.size() <= filter_index)
		{
			return cards;
		}

		// 先排除本次发动的来源实例,同名的其他卡仍参与条件检查和取对象
		if (call.args.size() > filter_index + 1)
		{
			const auto* exclude = as_argument<dsl::ValueClass::BOOL>(args, filter_index + 1);
			if (exclude == nullptr)
			{
				return std::nullopt;
			}
			if (*exclude)
			{
				std::erase(static_cast<Group::value_type&>(cards), context.source);
			}
		}
		return filter(call.args[filter_index], cards, context);
	}

	auto Interpreter::evaluate_arguments(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<argument_list_type>
	{
		argument_list_type values{};
		values.reserve(call.args.size());

		for (std::size_t i = 0; i < call.args.size(); ++i)
		{
			// 作用域参数由原语按候选逐个求值
			if (i < definition.params.size() && std::holds_alternative<dsl::ParamDefinition::Scoped>(definition.params[i].kind))
			{
				values.push_back(std::nullopt);
				continue;
			}

			auto value = evaluate(call.args[i], context);
			if (!value.has_value())
			{
				return std::nullopt;
			}

			values.push_back(*std::move(value));
		}

		return values;
	}

	auto Interpreter::invoke(const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto* definition = card_set_.vocabulary().find(call.primitive);
		if (definition == nullptr)
		{
			return std::nullopt;
		}

		// 表中只保存成员函数指针,调用时才绑定当前解释器,所有对局共用一份
		const static auto invoke_handlers = make_invoke_handlers();

		const auto index = static_cast<std::size_t>(std::to_underlying(call.primitive));
		if (index >= invoke_handlers.size())
		{
			return std::nullopt;
		}

		const auto handler = invoke_handlers[index];
		if (handler == nullptr)
		{
			// 该原语没有实现:交给调用方按"未实现"处理
			// - 判定与执行必须同样失败,否则判定会说"可行"而真实执行失败
			return std::nullopt;
		}

		// 干跑由原语自己处理:先做完整校验,再在写状态前提前返回
		//
		// 判定能否发动时要跑完整段condition/cost/target,一旦有原语漏判就会静默改状态,目录与实际执行随之分叉
		// 这里在唯一漏斗上前后各取一次状态指纹比对
		// 只在Debug构建生效
#ifndef NDEBUG
		const auto dry_run_before = context.mode == InvokeMode::DRY_RUN ? state_.get().hash() : std::uint64_t{0};
#endif

		auto value = (this->*handler)(*definition, call, context);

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
		const dsl::PrimitiveCall primitive{.primitive = call.primitive, .args = call.args};
		auto& events = context.pending_events;
		const auto before = events.size();
		auto value = invoke(primitive, context);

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

		// 向脚本绑定实抽张数,未抽足者随本环返回
		if (call.primitive == dsl::Primitive::DRAW)
		{
			LIBASSERT_DEBUG_ASSERT(std::holds_alternative<DrawResult>(*value));
			const auto& draw_result = std::get<DrawResult>(*value);

			if (call.binding.has_value())
			{
				context.frame.bindings.insert_or_assign(*call.binding, Integer{draw_result.drawn});
			}

			// 即使未抽足,本环仍可能需要按实抽数继续选卡
			return StatementResult{StatementFlow::CONTINUE, {.losers = draw_result.insufficient, .reason = domain::WinReason::DECK_OUT}};
		}

		// 同一次效果伤害先处理所有玩家,双方LP同时归零时保留双方败北的结果
		if (call.primitive == dsl::Primitive::EFFECT_DAMAGE && context.mode != InvokeMode::DRY_RUN)
		{
			const state::Query query{state_};

			if (const auto losers = query.players_without_life_points();
				!losers.empty())
			{
				return StatementResult{StatementFlow::RETURN, {.losers = losers, .reason = domain::WinReason::LIFE_POINTS}};
			}
		}

		if (call.primitive == dsl::Primitive::PICK_TARGET && context.mode != InvokeMode::DRY_RUN)
		{
			if (call.binding.has_value())
			{
				context.frame.bindings.insert_or_assign(*call.binding, Targets{std::get<Group>(*value)});
				return StatementResult{StatementFlow::CONTINUE, {}};
			}
		}

		if (call.binding.has_value())
		{
			context.frame.bindings.insert_or_assign(*call.binding, *std::move(value));
		}

		return StatementResult{StatementFlow::CONTINUE, {}};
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

							const auto* condition = as<dsl::ValueClass::BOOL>(*value);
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

							const auto* condition = as<dsl::ValueClass::BOOL>(*value);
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

							const auto* group = as<dsl::ValueClass::GROUP>(*value);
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

	auto Interpreter::destroy_cards(const std::span<const state::reference_slot_type> cards, const domain::Reason reason, Context& context) const noexcept -> void
	{
		// 细分原因也要检查对应的抗性。DESTROY 在本引擎中特指效果破坏
		const auto battle = reason == domain::Reason::BATTLE || reason == domain::Reason::BATTLE_DESTROY;
		const auto effect = reason == domain::Reason::EFFECT || reason == domain::Reason::DESTROY || reason == domain::Reason::SELF_EFFECT;
		utility::EnumMask reasons{reason};

		if (battle)
		{
			reasons = {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY};
		}
		else if (effect)
		{
			reasons = {reason, domain::Reason::EFFECT, domain::Reason::DESTROY};
		}

		state::reference_slots_type destroyed{};
		destroyed.reserve(cards.size());
		for (const auto card: cards)
		{
			if (const auto zone = state::zone_of(card);
				// 墓地/除外区的卡牌无法被破坏
				zone == domain::Zone::GRAVEYARD || zone == domain::Zone::BANISHED || zone == domain::Zone::NOT_EXIST)
			{
				continue;
			}

			if (const auto protections = state_resolver_.protections(card);
				!protections.empty())
			{
				if (battle && protections.contains(domain::Protection::BATTLE))
				{
					continue;
				}
				if (effect && (protections.contains(domain::Protection::DESTROY) || immune_to_effect(card, protections, context)))
				{
					continue;
				}
			}

			if (!std::ranges::contains(destroyed, card))
			{
				destroyed.push_back(card);
			}
		}

		for (state::Modify modify{state_};
		     const auto card: destroyed)
		{
			modify.move_to_graveyard(modify.acquire(card), reasons);

			if (battle)
			{
				context.pending_events.emplace_back(domain::EventCode::BATTLE_DESTROYED, card);
			}
			context.pending_events.emplace_back(domain::EventCode::DESTROYED, card);
			if (effect)
			{
				context.pending_events.emplace_back(domain::EventCode::EFFECT_DESTROYED, card);
			}
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}
	}

	auto Interpreter::try_negate(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context, const ChainLink::Flag flag) const noexcept -> std::optional<bool>
	{
		auto* link = context.previous_link();
		if (link == nullptr)
		{
			return std::nullopt;
		}

		if (!evaluate_arguments(definition, call, context).has_value())
		{
			return std::nullopt;
		}

		const auto* effect = card_set_.find_effect(link->effect_ref());
		if (effect == nullptr)
		{
			return std::nullopt;
		}

		// 来源卡失去关联后仍可无效该环,不再读取移动后卡片的抗性
		if (
			context.mode == InvokeMode::DRY_RUN ||
			(link->source_relation().related() && immune_to_effect(link->source(), state_resolver_.protections(link->source()), context))
		)
		{
			return false;
		}

		switch (flag)
		{
			case ChainLink::Flag::ACTIVATION_NEGATED:
			{
				if (link->activation_negated() || effect->properties.contains(dsl::EffectProperty::CANNOT_NEGATE_ACTIVATION))
				{
					return false;
				}

				link->negate_activation();
				return true;
			}
			case ChainLink::Flag::EFFECT_NEGATED:
			{
				if (link->effect_negated() || effect->properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT))
				{
					return false;
				}

				link->negate_effect();
				return true;
			}
			case ChainLink::Flag::MUTEX_INSERTED:
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Interpreter::find_cards(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* players_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 0);
		const auto* zones_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 1);
		if (players_mask == nullptr || zones_mask == nullptr)
		{
			return std::nullopt;
		}

		const auto players = players_of(context, *players_mask);
		const auto zones = to_enum_mask<domain::Zone>(*zones_mask);
		auto candidates = collect(players, zones);

		if (call.args.size() > 2)
		{
			auto filtered = filter(call.args[2], candidates, context);
			if (!filtered.has_value())
			{
				return std::nullopt;
			}

			candidates = *std::move(filtered);
		}

		return Group{std::move(candidates)};
	}

	auto Interpreter::exists_matching(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* min = as_argument<dsl::ValueClass::INT>(*args, 2);
		if (min == nullptr || *min < 0)
		{
			return std::nullopt;
		}

		const auto required = static_cast<Group::size_type>(*min);
		// 无filter时只关心张数(如发动抽二魔法前检查卡组余量),无需收集所有实例
		if (call.args.size() == 3)
		{
			const auto* players_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 0);
			const auto* zones_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 1);
			if (players_mask == nullptr || zones_mask == nullptr)
			{
				return std::nullopt;
			}
			const auto players = players_of(context, *players_mask);
			const auto zones = to_enum_mask<domain::Zone>(*zones_mask);
			const state::Query query{state_};

			const auto count = std::ranges::fold_left(
				players,
				Group::size_type{0},
				[&](const Group::size_type total, const domain::Player player) noexcept -> Group::size_type
				{
					return total + query.count_zones_card(player, zones);
				}
			);

			return Boolean{count >= required};
		}

		const auto filtered = candidates_for(call, *args, 3, context);
		if (!filtered.has_value())
		{
			return std::nullopt;
		}

		return Boolean{filtered->size() >= required};
	}

	auto Interpreter::pick(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* min = as_argument<dsl::ValueClass::INT>(*args, 2);
		const auto* max = as_argument<dsl::ValueClass::INT>(*args, 3);
		if (min == nullptr || max == nullptr || *min < 0 || *min > *max)
		{
			return std::nullopt;
		}

		const auto candidates = candidates_for(call, *args, 4, context);
		if (!candidates)
		{
			return std::nullopt;
		}

		// 结算时可能已无候选,不询问玩家
		// 返回空组后由脚本决定哪些步骤仍可处理
		// - 发动时的代价和对象仍须满足最低张数,玩家的非法答复也不能当成空组
		if (definition.primitive == dsl::Primitive::PICK_RESOLUTION && (candidates->empty() || *max == 0))
		{
			return Group{};
		}

		auto selected = select(context, *candidates, static_cast<std::size_t>(*min), static_cast<std::size_t>(*max));
		if (!selected.has_value())
		{
			return std::nullopt;
		}

		return *std::move(selected);
	}

	auto Interpreter::destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		const auto* reason = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (cards == nullptr || reason == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		const auto cause = static_cast<domain::Reason>(static_cast<std::underlying_type_t<domain::Reason>>(*reason));
		destroy_cards(*cards, cause, context);

		return Void{};
	}

	auto Interpreter::discard(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context), domain::Reason::DISCARD});

			context.pending_events.emplace_back(domain::EventCode::DISCARDED, card);
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	auto Interpreter::reveal(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// Group内是引用,无需验证实例

		return Void{};
	}

	auto Interpreter::send_to_graveyard(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context)});

			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	auto Interpreter::return_to_deck(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		auto shuffle = true;
		if (const auto* value = as_argument<dsl::ValueClass::BOOL>(*args, 1);
			value != nullptr)
		{
			shuffle = static_cast<bool>(*value);
		}

		auto top = false;
		if (const auto* value = as_argument<dsl::ValueClass::BOOL>(*args, 2);
			value != nullptr)
		{
			top = static_cast<bool>(*value);
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		std::vector<domain::Player> owners{};
		for (const auto card: *cards)
		{
			auto* instance = &modify.acquire(card);
			if (instance == nullptr)
			{
				return std::nullopt;
			}

			const auto owner = card.get().owner();
			if (top)
			{
				modify.move_to_deck_top(modify.acquire(card), {move_reason(context)});
			}
			else
			{
				modify.move_to_deck(modify.acquire(card), {move_reason(context)});
			}

			context.pending_events.emplace_back(domain::EventCode::RETURNED_TO_DECK, card);

			if (!std::ranges::contains(owners, owner))
			{
				owners.push_back(owner);
			}
		}

		if (shuffle)
		{
			for (const auto owner: owners)
			{
				modify.shuffle_deck(owner, random_.get());
			}
		}

		return Void{};
	}

	auto Interpreter::release(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context), domain::Reason::RELEASE});

			context.pending_events.emplace_back(domain::EventCode::RELEASED, card);
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	auto Interpreter::is_code(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* code = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || code == nullptr)
		{
			return std::nullopt;
		}

		const auto expected = static_cast<domain::CardCode>(
			static_cast<std::underlying_type_t<domain::CardCode>>(*code)
		);
		return Boolean{state_resolver_.has_code(*card, expected)};
	}

	auto Interpreter::is_card_type(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* kind = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		const auto result = state_resolver_.contains_card_type(*card, value);
		return Boolean{result};
	}

	auto Interpreter::origin_is_card_type(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* kind = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		return Boolean{state_resolver_.origin_is_card_type(*card, value)};
	}

	auto Interpreter::is_card_subtype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* subtype = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		const auto result = state_resolver_.contains_card_subtype(*card, value);
		return Boolean{result};
	}

	auto Interpreter::origin_is_card_subtype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* subtype = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		return Boolean{state_resolver_.origin_is_card_subtype(*card, value)};
	}

	auto Interpreter::is_attribute(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* attribute = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		const auto result = state_resolver_.contains_attribute(*card, value);
		return Boolean{result};
	}

	auto Interpreter::origin_is_attribute(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* attribute = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		return Boolean{state_resolver_.origin_is_attribute(*card, value)};
	}

	auto Interpreter::is_race(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* race = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		const auto result = state_resolver_.contains_race(*card, value);
		return Boolean{result};
	}

	auto Interpreter::origin_is_race(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* race = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		return Boolean{state_resolver_.origin_is_race(*card, value)};
	}

	auto Interpreter::is_archetype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* archetype = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{state_resolver_.has_archetype(*card, id)};
	}

	auto Interpreter::origin_is_archetype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* archetype = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{state_resolver_.origin_has_archetype(*card, id)};
	}

	auto Interpreter::is_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* level = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return Boolean{false};
		}

		const auto value = static_cast<std::underlying_type_t<domain::LevelRank>>(*level);
		return Boolean{state_resolver_.level(*card) == value};
	}

	auto Interpreter::origin_is_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* level = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.origin_is_monster_card(*card))
		{
			return Boolean{false};
		}

		const auto value = static_cast<std::underlying_type_t<domain::LevelRank>>(*level);
		return Boolean{state_resolver_.origin_level(*card) == value};
	}

	auto Interpreter::can_change_to_face_down(
		const dsl::PrimitiveDefinition& definition,
		const dsl::PrimitiveCall& call,
		Context& context
	) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		const auto placement = static_cast<const state::CardInstance&>(*card).placement();
		const auto* monster = std::get_if<domain::MonsterPlacement>(&placement);
		const auto* extra_monster = std::get_if<domain::ExtraMonsterPlacement>(&placement);
		if (monster == nullptr && extra_monster == nullptr)
		{
			return Value{Boolean{false}};
		}

		const auto position = monster != nullptr ? monster->position : extra_monster->position;
		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return Value{Boolean{false}};
		}

		if (static_cast<const state::CardInstance&>(*card).is_token() || state_resolver_.contains_card_subtype(*card, domain::CardSubtype::LINK))
		{
			return Value{Boolean{false}};
		}

		return Value{Boolean{true}};
	}

	auto Interpreter::is_in_zone(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* zones = as_argument<dsl::ValueClass::ENUM_SET>(*args, 1);
		if (card == nullptr || zones == nullptr)
		{
			return std::nullopt;
		}

		const auto zones_mask = to_enum_mask<domain::Zone>(*zones);
		const auto zone = state::zone_of(*card);

		return Boolean{zones_mask.contains(zone)};
	}

	auto Interpreter::is_face_up(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		const auto placement = static_cast<const state::CardInstance&>(*card).placement();

		if (const auto position = domain::position_of(placement);
			position.has_value())
		{
			return Boolean{*position == domain::Position::FACE_UP_ATTACK || *position == domain::Position::FACE_UP_DEFENSE};
		}

		// 墓地是表侧表示
		return Boolean{std::holds_alternative<domain::GraveyardPlacement>(placement)};
	}

	auto Interpreter::meets_revive_limit(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Boolean{state_resolver_.contains_card_type(*card, domain::CardType::MONSTER) && satisfies_revive_limit(state_resolver_, *card)};
	}

	auto Interpreter::sent_to_graveyard_this_turn(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const state::Query query{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (state::zone_of(*card) != domain::Zone::GRAVEYARD)
		{
			return Boolean{false};
		}

		return Boolean{static_cast<const state::CardInstance&>(*card).move_provenance().turn_id == query.turn_id()};
	}

	auto Interpreter::summoned_from_hand(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Boolean{domain::zone_of(static_cast<const state::CardInstance&>(*card).summon_record().from) == domain::Zone::HAND};
	}

	auto Interpreter::level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.level(*card)};
	}

	auto Interpreter::origin_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.origin_level(*card)};
	}

	auto Interpreter::attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		// 原本值 + 静态修饰(原本值见 origin_attack)
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.attack(*card)};
	}

	auto Interpreter::origin_attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.origin_attack(*card)};
	}

	auto Interpreter::defense(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		// 原本值 + 静态修饰(原本值见 origin_defense)
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.defense(*card)};
	}

	auto Interpreter::origin_defense(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{state_resolver_.origin_defense(*card)};
	}

	auto Interpreter::this_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		return Card{context.source};
	}

	auto Interpreter::candidate_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		if (context.frame.element_scopes.empty())
		{
			return std::nullopt;
		}

		return Card{context.frame.element_scopes.back()};
	}

	auto Interpreter::chain_exists(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		return Boolean{context.has_linked_chain()};
	}

	auto Interpreter::chain_is_card_activation(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		const auto* previous_link = context.previous_link();
		if (previous_link == nullptr)
		{
			return Boolean{false};
		}

		// 此原语检查直接连锁,即使更早有魔陷卡片发动也只看紧邻的一环
		const auto* effect = card_set_.find_effect(previous_link->effect_ref());
		if (effect == nullptr)
		{
			return std::nullopt;
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
		if (activated == nullptr)
		{
			return Boolean{false};
		}

		return Boolean{std::holds_alternative<dsl::CardActivation>(activated->activation)};
	}

	auto Interpreter::event_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (!evaluate_arguments(definition, call, context).has_value() || !context.event.has_value())
		{
			return std::nullopt;
		}

		const auto* card = context.event->payload.sole_card();
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Card{*card};
	}

	auto Interpreter::event_cards(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (!evaluate_arguments(definition, call, context).has_value() || !context.event.has_value())
		{
			return std::nullopt;
		}

		const auto& cards = context.event->payload.cards;
		if (cards.empty())
		{
			return std::nullopt;
		}

		return Group{cards};
	}

	auto Interpreter::event_amount(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		if (!context.event.has_value() || !context.event->payload.amount.has_value())
		{
			return std::nullopt;
		}

		return Integer{*context.event->payload.amount};
	}

	auto Interpreter::event_player(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		if (!context.event.has_value() || !context.event->payload.player.has_value())
		{
			return std::nullopt;
		}

		const auto relative = *context.event->payload.player == context.controller ? 0 : 1;
		return Integer{relative};
	}

	auto Interpreter::group_size(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* group = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (group == nullptr)
		{
			return std::nullopt;
		}

		return Integer{static_cast<Integer::value_type>(group->size())};
	}

	auto Interpreter::sole_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* group = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (group == nullptr || group->size() != 1)
		{
			return std::nullopt;
		}

		return Card{*group->begin()};
	}

	auto Interpreter::equipped_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		std::ignore = this;
		std::ignore = definition;
		std::ignore = call;
		std::ignore = context;

		LIBASSERT_DEBUG_ASSERT(false, "primitive `equipped_card` is not implemented");

		return std::nullopt;
	}

	auto Interpreter::has_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{state_};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.has_state(*card, state_key)};
	}

	auto Interpreter::state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{state_};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Integer{query.state(*card, state_key)};
	}

	auto Interpreter::state_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* target = as_argument<dsl::ValueClass::CARD>(*args, 2);
		if (card == nullptr || key == nullptr || target == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{state_};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.state_card(*card, state_key, *target)};
	}

	auto Interpreter::has_player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* player = as_argument<dsl::ValueClass::INT>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (player == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{state_};
		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.has_player_state(state_player, state_key)};
	}

	auto Interpreter::player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* player = as_argument<dsl::ValueClass::INT>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (player == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{state_};
		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Integer{query.player_state(state_player, state_key)};
	}

	auto Interpreter::draw(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* players_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 0);
		const auto* count = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (players_mask == nullptr || count == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN || *count <= 0)
		{
			return DrawResult{};
		}

		const state::Query query{state_};
		state::Modify modify{state_};

		DrawResult result{};

		for (const auto players = players_of(context, *players_mask);
		     const auto player: players)
		{
			const auto peek_result = query.deck_peek(player, static_cast<state::Query::size_type>(*count));
			// 必须抽的张数超过余量才判负,恰好抽完仍可继续决斗
			// - 先记录败方,即使一张也抽不到,仍要处理同时抽卡的另一方(如变形壶)
			if (peek_result.insufficient())
			{
				result.insufficient.add_with(player);
			}

			if (peek_result.cards.empty())
			{
				continue;
			}

			auto cards = modify.draw_available_cards(peek_result);
			result.drawn = result.drawn + static_cast<Integer::value_type>(cards.size());

			const auto amount = static_cast<EventPayload::value_type>(cards.size());
			context.pending_events.emplace_back(domain::EventCode::CARD_DRAWN, std::move(cards), player, amount);
		}

		// 如`星云新宇侠`部分抽到且有候选时仍要选卡,流程层在本环返回后检查败方
		return result;
	}

	auto Interpreter::add_to_hand(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			// 额外卡组怪兽可以成为回收对象,实际回额外卡组,不产生加入手牌事件
			if (state_resolver_.origin_is_card_subtypes(card, extra_deck_subtypes))
			{
				modify.move_to_extra_deck(modify.acquire(card), {domain::Reason::EFFECT});

				context.pending_events.emplace_back(domain::EventCode::SENT_TO_EXTRA_DECK, card);
				continue;
			}

			modify.move_to_hand(modify.acquire(card), {domain::Reason::EFFECT}, domain::Position::FACE_DOWN_DEFENSE);

			context.pending_events.emplace_back(domain::EventCode::RETURNED_TO_HAND, card);
		}

		return Void{};
	}

	auto Interpreter::grant_normal_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		if (cards == nullptr || cards->empty())
		{
			return std::nullopt;
		}

		auto consume_turn_limit = false;
		if (const auto* value = as_argument<dsl::ValueClass::BOOL>(*args, 1);
			value != nullptr)
		{
			consume_turn_limit = static_cast<bool>(*value);
		}

		// 干跑:只确认候选成立,不真的授予
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		context.pending_actions.emplace_back(
			AdditionalNormalSummonRequestAction
			{
					.player = context.controller,
					.consume_turn_limit = consume_turn_limit,
					.candidates = *cards,
			}
		);

		return Void{};
	}

	auto Interpreter::banish(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		const auto* face_down = as_argument<dsl::ValueClass::BOOL>(*args, 1);
		if (cards == nullptr || face_down == nullptr)
		{
			return std::nullopt;
		}

		const auto position = *face_down ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK;

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			modify.move_to_banished(modify.acquire(card), {move_reason(context)}, position);

			context.pending_events.emplace_back(domain::EventCode::BANISHED, card);
		}

		return Void{};
	}

	auto Interpreter::effect_damage(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* players_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 0);
		const auto* amount = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (players_mask == nullptr || amount == nullptr)
		{
			return std::nullopt;
		}

		const auto players = players_of(context, *players_mask);
		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto player: players)
		{
			modify.change_life_points(player, -value);

			context.pending_events.emplace_back(domain::EventCode::EFFECT_DAMAGE, context.source, player, value);
		}

		return Void{};
	}

	auto Interpreter::recover_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* players_mask = as_argument<dsl::ValueClass::ENUM_SET>(*args, 0);
		const auto* amount = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (players_mask == nullptr || amount == nullptr)
		{
			return std::nullopt;
		}

		const auto players = players_of(context, *players_mask);
		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto player: players)
		{
			modify.change_life_points(player, value);

			context.pending_events.emplace_back(domain::EventCode::RECOVERED, context.source, player, value);
		}

		return Void{};
	}

	auto Interpreter::pay_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* amount = as_argument<dsl::ValueClass::INT>(*args, 0);
		if (amount == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);
		if (value < 0 || query.life_points(context.controller) < value)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.change_life_points(context.controller, -value);
		return Void{};
	}

	auto Interpreter::pay_half_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		if (const auto args = evaluate_arguments(definition, call, context);
			!args.has_value())
		{
			return std::nullopt;
		}

		const auto life = query.life_points(context.controller);
		// 支付一半时对剩余 LP 四舍五入,如 125 支付 62 后剩 63
		const auto amount = life / 2;

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.change_life_points(context.controller, -amount);

		return Void{};
	}

	auto Interpreter::change_position(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* position = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (card == nullptr || position == nullptr)
		{
			return std::nullopt;
		}

		const auto placement = static_cast<const state::CardInstance&>(*card).placement();
		const auto value = static_cast<domain::Position>(static_cast<std::underlying_type_t<domain::Position>>(*position));

		const auto updated = std::visit(
			utility::Overloaded
			{
					[&](const domain::MonsterPlacement p) noexcept -> std::optional<domain::Placement>
					{
						return domain::Placement{domain::MonsterPlacement{.column = p.column, .position = value}};
					},
					[&](const domain::ExtraMonsterPlacement p) noexcept -> std::optional<domain::Placement>
					{
						return domain::Placement{domain::ExtraMonsterPlacement{.column = p.column, .position = value}};
					},
					[&](const domain::SpellTrapPlacement p) noexcept -> std::optional<domain::Placement>
					{
						return domain::Placement{domain::SpellTrapPlacement{.column = p.column, .position = value}};
					},
					[&](const domain::FieldSpellPlacement) noexcept -> std::optional<domain::Placement>
					{
						return domain::Placement{domain::FieldSpellPlacement{.position = value}};
					},
					[]([[maybe_unused]] const auto& unhandled) noexcept -> std::optional<domain::Placement>
					{
						return std::nullopt;
					},
			},
			placement
		);

		if (!updated.has_value())
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		if (modify.change_position(modify.acquire(*card), value))
		{
			// 里侧 → 表侧:翻转时点(效果翻面不是反转召唤)
			context.pending_events.emplace_back(domain::EventCode::FLIP, *card);
		}

		return Void{};
	}

	auto Interpreter::prevent_attack_this_turn(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (const auto zone = state::zone_of(*card);
			zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER)
		{
			return std::nullopt;
		}

		if (static_cast<const state::CardInstance&>(*card).has_attacked())
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.prevent_attack(modify.acquire(*card));

		return Void{};
	}

	auto Interpreter::set_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* value = as_argument<dsl::ValueClass::INT>(*args, 2);
		if (card == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = card_set_.states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::CARD)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_state(modify.acquire(*card), state_key, declaration->lifetime, *value);

		return Void{};
	}

	auto Interpreter::set_state_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* value = as_argument<dsl::ValueClass::CARD>(*args, 2);
		if (card == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = card_set_.states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::CARD)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_state(modify.acquire(*card), state_key, declaration->lifetime, *value);

		return Void{};
	}

	auto Interpreter::set_player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* player = as_argument<dsl::ValueClass::INT>(*args, 0);
		const auto* key = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* value = as_argument<dsl::ValueClass::INT>(*args, 2);
		if (player == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = card_set_.states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::PLAYER)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_player_state(state_player, state_key, declaration->lifetime, static_cast<std::int32_t>(*value));

		return Void{};
	}

	auto Interpreter::grant_numeric_property(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value() || args->size() != 4)
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		const auto* property = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* amount = as_argument<dsl::ValueClass::INT>(*args, 2);
		const auto* lifetime = as_argument<dsl::ValueClass::INT>(*args, 3);
		if (cards == nullptr || property == nullptr || amount == nullptr || lifetime == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			const auto property_value = static_cast<state::LingeringModifier::value_type>(*property);
			const auto amount_value = static_cast<state::LingeringModifier::value_type>(*amount);
			const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

			modify.add_lingering_modifier(
				{
						.source = context.source,
						.target = card,
						.primitive = dsl::Primitive::ADD_NUMERIC_PROPERTY,
						.lifetime = lifetime_value,
						.args = {property_value, amount_value},
				}
			);
		}

		return Void{};
	}

	auto Interpreter::negate_effects(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value() || args->size() != 2)
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		const auto* lifetime = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (cards == nullptr || lifetime == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

			modify.add_lingering_modifier(
				{
						.source = context.source,
						.target = card,
						.primitive = dsl::Primitive::NEGATE_EFFECTS,
						.lifetime = lifetime_value,
						.args = {},
				}
			);
		}

		return Void{};
	}

	auto Interpreter::cannot_activate_effects(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value() || args->size() != 2)
		{
			return std::nullopt;
		}

		const auto* cards = as_argument<dsl::ValueClass::GROUP>(*args, 0);
		const auto* lifetime = as_argument<dsl::ValueClass::INT>(*args, 1);
		if (cards == nullptr || lifetime == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

			modify.add_lingering_modifier(
				{
						.source = context.source,
						.target = card,
						.primitive = dsl::Primitive::CANNOT_ACTIVATE_EFFECTS,
						.lifetime = lifetime_value,
						.args = {},
				}
			);
		}

		return Void{};
	}

	auto Interpreter::special_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		const auto* method = as_argument<dsl::ValueClass::INT>(*args, 1);
		const auto* position = as_argument<dsl::ValueClass::INT>(*args, 2);

		if (card == nullptr || method == nullptr || position == nullptr)
		{
			return std::nullopt;
		}

		if (!state_resolver_.contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Position>(static_cast<std::underlying_type_t<domain::Position>>(*position));
		if (value != domain::Position::FACE_UP_ATTACK && value != domain::Position::FACE_UP_DEFENSE)
		{
			return std::nullopt;
		}

		const auto method_value = static_cast<domain::SummonMethod>(static_cast<std::underlying_type_t<domain::SummonMethod>>(*method));
		const auto from = static_cast<const state::CardInstance&>(*card).placement();
		const auto source_zone = state::zone_of(*card);
		if (source_zone != domain::Zone::MONSTER && source_zone != domain::Zone::EXTRA_MONSTER && !satisfies_revive_limit(state_resolver_, *card))
		{
			return std::nullopt;
		}

		auto candidates = query.collect_monster_empty_zone(context.controller);

		// 干跑:有落点即可行,不消耗落点决策
		if (context.mode == InvokeMode::DRY_RUN)
		{
			if (candidates.empty())
			{
				return std::nullopt;
			}

			return Void{};
		}

		// 效果特招在结算到这一环时立刻落地(不另开连锁,也没有可被"无效召唤"的宣言窗口)
		// - 落地成功的事件进pending_events,由流程层在本条连锁结算完之后开新时点
		const auto location = selector_.get().select_monster_location(context.controller, *card, candidates);
		if (!location.has_value() || !std::ranges::contains(candidates, *location))
		{
			return std::nullopt;
		}

		modify.move_to_monster(modify.acquire(*card), context.controller, {domain::Reason::EFFECT}, domain::MonsterPlacement{.column = location->column, .position = value});
		modify.set_summon_record(modify.acquire(*card), state_resolver_.card_subtypes(*card), context.controller, method_value, from, {});

		context.pending_events.emplace_back(domain::EventCode::SPECIAL_SUMMON_SUCCESS, *card);

		return Void{};
	}

	auto Interpreter::ritual_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* position_value = as_argument<dsl::ValueClass::INT>(*args, 0);
		if (position_value == nullptr)
		{
			return std::nullopt;
		}

		const auto position = static_cast<domain::Position>(static_cast<std::underlying_type_t<domain::Position>>(*position_value));
		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return std::nullopt;
		}

		// 仪式怪兽:自己手牌、仪式怪兽、脚本含RitualProcedure
		auto monster_candidates = collect({&context.controller, 1}, utility::EnumMask{domain::Zone::HAND});
		std::erase_if(
			monster_candidates.operator Group::value_type&(),
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				const auto code = card.get().code();
				LIBASSERT_DEBUG_ASSERT(code.has_value());
				if (!code.has_value())
				{
					// 里侧?
					return true;
				}

				if (
					!state_resolver_.contains_card_type(card, domain::CardType::MONSTER) ||
					!state_resolver_.contains_card_subtype(card, domain::CardSubtype::RITUAL)
				)
				{
					return true;
				}

				const auto* script = card_set_.find_script(*code);
				if (script == nullptr)
				{
					return true;
				}

				return std::ranges::none_of(
					script->summons,
					[](const dsl::SummonProcedure& summon) noexcept -> bool
					{
						return std::holds_alternative<dsl::RitualProcedure>(summon);
					}
				);
			}
		);

		if (call.args.size() > 1)
		{
			auto filtered = filter(call.args[1], monster_candidates, context);
			if (!filtered.has_value())
			{
				return std::nullopt;
			}

			monster_candidates = *std::move(filtered);
		}

		const auto selected_monster = select(context, monster_candidates, 1, 1);
		if (!selected_monster.has_value() || selected_monster->empty())
		{
			return std::nullopt;
		}

		const auto& monster = selected_monster->begin()->get();
		const auto code = monster.code();
		LIBASSERT_DEBUG_ASSERT(code.has_value());
		if (!code.has_value())
		{
			// 里侧?
			return std::nullopt;
		}

		const auto* script = card_set_.find_script(*code);
		if (script == nullptr)
		{
			return std::nullopt;
		}

		const auto* procedure = [&]() noexcept -> const dsl::RitualProcedure*
		{
			for (const auto& summon: script->summons)
			{
				if (const auto* ritual = std::get_if<dsl::RitualProcedure>(&summon);
					ritual != nullptr)
				{
					return ritual;
				}
			}
			return nullptr;
		}();
		if (procedure == nullptr)
		{
			return std::nullopt;
		}

		Context monster_context{monster.controller(), monster};
		const auto target = evaluate(procedure->level, monster_context);
		if (!target.has_value())
		{
			return std::nullopt;
		}

		const auto* target_level = std::get_if<Integer>(&*target);
		if (target_level == nullptr || *target_level < 0)
		{
			return std::nullopt;
		}

		// 素材:自己手牌/场上表侧怪兽,排除仪式怪兽自身,再按 procedure 谓词过滤
		auto material_candidates = collect(
			{&context.controller, 1},
			utility::EnumMask{domain::Zone::HAND, domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER}
		);
		std::erase_if(
			material_candidates.operator Group::value_type&(),
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				if (card == monster)
				{
					return true;
				}

				const auto* instance = &card.get();
				if (instance->controller() != context.controller)
				{
					return true;
				}

				const auto zone = state::zone_of(card);
				if (zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER)
				{
					return false;
				}

				const auto field_info = domain::field_info_of(instance->placement());
				return
						!field_info.has_value() ||
						(
							field_info->position != domain::Position::FACE_UP_ATTACK &&
							field_info->position != domain::Position::FACE_UP_DEFENSE
						);
			}
		);

		auto filtered = filter(procedure->material, material_candidates, monster_context);
		if (!filtered.has_value())
		{
			return std::nullopt;
		}

		const auto selected_materials = select(context, *filtered, 1, filtered->size());
		if (!selected_materials.has_value() || selected_materials->empty())
		{
			return std::nullopt;
		}

		std::uint64_t total_level{};
		for (const auto material: *selected_materials)
		{
			total_level += static_cast<std::uint64_t>(state_resolver_.level(material));
		}

		if (std::cmp_not_equal(total_level, target_level->operator Integer::value_type()))
		{
			return std::nullopt;
		}

		auto candidates = query.collect_monster_empty_zone(context.controller);

		// 干跑:有落点即可行,不消耗落点决策
		if (context.mode == InvokeMode::DRY_RUN)
		{
			if (candidates.empty())
			{
				return std::nullopt;
			}

			return Void{};
		}

		const auto location = selector_.get().select_monster_location(context.controller, monster, candidates);
		if (!location.has_value() || !std::ranges::contains(candidates, *location))
		{
			return std::nullopt;
		}

		const auto from = monster.placement();
		for (const auto material: *selected_materials)
		{
			auto* material_instance = &modify.acquire(material);

			modify.move_to_graveyard(*material_instance, {domain::Reason::RITUAL});
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, material);
		}

		modify.move_to_monster(
			modify.acquire(monster),
			{domain::Reason::EFFECT},
			{.column = location->column, .position = position}
		);
		modify.set_summon_record(
			modify.acquire(monster),
			state_resolver_.card_subtypes(monster),
			context.controller,
			domain::SummonMethod::RITUAL,
			from,
			{selected_materials->begin(), selected_materials->end()}
		);

		context.pending_events.emplace_back(domain::EventCode::SPECIAL_SUMMON_SUCCESS, monster);

		return Void{};
	}

	auto Interpreter::negate_activation(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto negated = try_negate(definition, call, context, ChainLink::Flag::ACTIVATION_NEGATED);
			!negated.has_value())
		{
			return std::nullopt;
		}

		return Void{};
	}

	auto Interpreter::negate_activation_and_destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto negated = try_negate(definition, call, context, ChainLink::Flag::ACTIVATION_NEGATED);
		if (!negated.has_value())
		{
			return std::nullopt;
		}

		if (const auto* link = context.previous_link();
			*negated && link->source_relation().related())
		{
			const auto source = link->source();
			destroy_cards({&source, 1}, domain::Reason::EFFECT, context);
		}

		return Void{};
	}

	auto Interpreter::negate_effect(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		if (const auto negated = try_negate(definition, call, context, ChainLink::Flag::EFFECT_NEGATED);
			!negated.has_value())
		{
			return std::nullopt;
		}

		return Void{};
	}

	auto Interpreter::negate_effect_and_destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto negated = try_negate(definition, call, context, ChainLink::Flag::EFFECT_NEGATED);
		if (!negated.has_value())
		{
			return std::nullopt;
		}

		if (const auto* link = context.previous_link();
			*negated && link->source_relation().related())
		{
			const auto source = link->source();
			destroy_cards({&source, 1}, domain::Reason::EFFECT, context);
		}

		return Void{};
	}

	auto Interpreter::negate_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		// 只无效本次宣言中的怪兽,后续破坏由卡片效果另行处理,离场不撤销无效事实
		const state::reference_slot_type target = *card;
		if (!context.event.has_value() || context.event->payload.sole_card() != &target.get())
		{
			return Void{};
		}

		if (context.mode == InvokeMode::EXECUTE)
		{
			if (const auto code = summon_negated_event(*context.event);
				code.has_value())
			{
				context.pending_events.emplace_back(*code, target);
			}
		}

		return Void{};
	}

	auto Interpreter::change_attack_target(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		const auto* card = as_argument<dsl::ValueClass::CARD>(*args, 0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:只确认参数成立,不产生动作
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		context.pending_actions.emplace_back(ChangeAttackTargetAction{.target = *card});

		return Void{};
	}

	auto Interpreter::negate_attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>
	{
		const auto args = evaluate_arguments(definition, call, context);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		// 干跑:不产生动作
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		context.pending_actions.emplace_back(NegateAttackAction{});

		return Void{};
	}

	Interpreter::Interpreter(state::State& state, std::mt19937_64& random, Selector& selector, content::CardSet cards) noexcept
		: state_{state},
		  random_{random},
		  selector_{selector},
		  card_set_{std::move(cards)},
		  state_resolver_{*this, state_, card_set_}
	{
#ifndef NDEBUG
		const auto handlers = make_invoke_handlers();
		for (const auto& definition: card_set_.vocabulary().definitions())
		{
			if (definition.kind == dsl::PrimitiveKind::STATIC)
			{
				continue;
			}

			const auto index = std::to_underlying(definition.primitive);
			LIBASSERT_DEBUG_ASSERT(index < handlers.size() && handlers[index] != nullptr, "原语缺少处理器", definition.name);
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
						return invoke(call, context);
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

							const auto value = as<dsl::ValueClass::BOOL>(*operand);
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

							const auto value = as<dsl::ValueClass::BOOL>(*evaluated);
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

						const auto lhs = as<dsl::ValueClass::INT>(operands->operator[](0));
						const auto rhs = as<dsl::ValueClass::INT>(operands->operator[](1));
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

						const auto lhs = as<dsl::ValueClass::INT>(operands->operator[](0));
						const auto rhs = as<dsl::ValueClass::INT>(operands->operator[](1));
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

			const auto condition = as<dsl::ValueClass::BOOL>(*value);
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

			if (const auto condition = as<dsl::ValueClass::BOOL>(*value);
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
			const auto* condition = value ? as<dsl::ValueClass::BOOL>(*value) : nullptr;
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
