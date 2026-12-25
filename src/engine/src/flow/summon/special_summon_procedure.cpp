#include <cg/flow/summon/special_summon_procedure.hpp>

#include <algorithm>
#include <array>
#include <ranges>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/execution/movement.hpp>
#include <cg/execution/summon/extra_summon_rules.hpp>

namespace cg::flow
{
	auto SpecialSummonProcedure::check_script_limit(
		const dsl::CardScript& script,
		const dsl::SpecialSummonRoute& route,
		const state::reference_slot_type source,
		const state::State& state
	) noexcept -> result_type<bool>
	{
		using enum domain::RejectReason;

		const state::Query query{state};

		if (const auto* rule = std::get_if<dsl::SummonProcedureRef>(&route))
		{
			const auto limited = dsl::limited_per_turn(script.summons[rule->index]);
			if (limited && query.used_summon_procedure(source.get().controller(), rule->code))
			{
				return fail(ALREADY_PERFORMED, "special summon limit reached");
			}

			return limited;
		}

		const auto& effect = script.effects[std::get<dsl::EffectRef>(route).index];
		if (query.effects_negated(source) && !effect.properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT))
		{
			return fail(CANNOT_ACTIVATE, "special summon effect negated");
		}
		if (!query.can_use(source, effect))
		{
			return fail(ALREADY_PERFORMED, "effect usage limit reached");
		}

		return effect.usage.has_value();
	}

	auto SpecialSummonProcedure::prepare(
		const state::reference_slot_type source,
		const SpecialSummonAction& action,
		const SpecialSummonAction::input_type& parameters,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor
	) noexcept -> result_type<ScriptSpecialSummonPlan>
	{
		using enum domain::RejectReason;

		const auto player = source.get().controller();
		const auto& groups = parameters.groups;
		const auto* script = executor.card_set().find_script(*source.get().code());
		const auto* spec = script ? script->find_special_summon(action.route) : nullptr;
		if (
			!spec ||
			groups.size() != spec->inputs.size() ||
			!executor.state_resolver().effective_contains_kind(source, domain::CardType::MONSTER)
		)
		{
			return fail(INVALID_TARGET, "invalid special summon route or inputs");
		}


		const auto limited = check_script_limit(*script, action.route, source, state);
		if (!limited)
		{
			return std::unexpected{limited.error()};
		}

		// 当前自身手续只支持出场到己方主怪兽区,额外卡组另有素材与落点规则
		const auto* destination = std::get_if<domain::MonsterPlacement>(&action.placement);
		if (
			action.player != domain::RelativePlayer::SELF ||
			!destination ||
			!std::ranges::contains(domain::field_columns, destination->column) ||
			state::is_field_zone(source) ||
			state::zone_of(source) == domain::Zone::EXTRA_DECK
		)
		{
			return fail(INVALID_TARGET, "invalid special summon location");
		}
		if (
			destination->position != domain::Position::FACE_UP_ATTACK &&
			(destination->position != domain::Position::FACE_UP_DEFENSE || executor.state_resolver().effective_contains_subtype(source, domain::CardSubtype::LINK))
		)
		{
			return fail(WRONG_POSITION, "invalid special summon position");
		}
		if (const state::Query query{state};
			!query.is_location_empty(player, domain::MonsterLocation{destination->column}))
		{
			return fail(ZONE_OCCUPIED, "special summon zone occupied");
		}

		std::vector<execution::Group> inputs;
		inputs.reserve(groups.size());
		for (const auto& group: groups)
		{
			auto& selected = inputs.emplace_back();
			for (const auto handle: group)
			{
				const auto instance = handles.resolve(handle);
				if (!instance)
				{
					return fail(INVALID_TARGET, "unknown special summon input");
				}

				selected.push_back(*instance);
			}
		}

		const auto& interpreter = executor.interpreter();
		auto bindings = interpreter.bind_special_summon(action.route, player, source, inputs);
		if (!bindings)
		{
			return fail(INVALID_TARGET, "special summon requirements not met");
		}

		if (!spec->cost.empty())
		{
			execution::Context trial{player, source};
			trial.mode = execution::InvokeMode::DRY_RUN;
			trial.frame = *bindings;

			if (!interpreter.execute(spec->cost, trial))
			{
				return fail(INVALID_TARGET, "cannot pay special summon cost");
			}
		}

		return ScriptSpecialSummonPlan
		{
				.card = source,
				.placement = *destination,
				.method = std::holds_alternative<dsl::SummonProcedureRef>(action.route) ? domain::SummonMethod::RULE_SPECIAL : domain::SummonMethod::EFFECT_SPECIAL,
				.limit = *limited ? std::optional{action.route} : std::nullopt,
				.cost = spec->cost,
				.frame = *std::move(bindings),
		};
	}

	auto SpecialSummonProcedure::place(
		ScriptSpecialSummonPlan& plan,
		state::State& state,
		const execution::EffectExecutor& executor,
		execution::PendingEventList& events
	) noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		if (!plan.cost.get().empty())
		{
			execution::Context context{plan.card.get().controller(), plan.card};
			context.frame = std::move(plan.frame);
			context.mode = execution::InvokeMode::PAY_COST;

			if (!executor.interpreter().execute(plan.cost, context))
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "special summon payment failed");
			}

			events.append_range(context.pending_events | std::views::as_rvalue);
		}

		co_return SummonAttempt
		{
				.card = plan.card,
				.method = plan.method,
				.from = place_monster(state, plan.card, plan.placement),
				.materials = {},
				.limit = plan.limit
		};
	}

	auto SpecialSummonProcedure::send_materials(state::State& state, const state::reference_slots_type& materials, const domain::Reason reason, execution::PendingEventList& events) noexcept -> void
	{
		const auto first = events.size();
		for (execution::Movement movement{state, events};
		     const auto material: materials)
		{
			movement.send_to_graveyard(material, {reason});
		}

		events.group_from(first);
		events.break_effect(events.size());
	}

	auto SpecialSummonProcedure::choose_extra_placement(
		const state::State& state,
		const state::reference_slot_type card,
		const execution::DecisionDriver& decisions
	) noexcept -> execution::Task<result_type<domain::AnyMonsterPlacement>>
	{
		const auto player = card.get().controller();
		const auto slots = execution::ExtraSummonRules::collect_field_occupancy(state, player).destinations({});
		if (slots.empty())
		{
			co_return fail(domain::RejectReason::RESOLUTION_FAILED, "no extra deck destination after moving materials");
		}

		const auto location = co_await decisions.ask<execution::MonsterLocationDecision>(
			{
					.player = player,
					.card = execution::Card{card},
					.candidates = slots
			}
		);
		if (!location.has_value())
		{
			co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid extra deck destination");
		}

		constexpr std::array positions{domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE};
		const auto position = co_await decisions.ask<execution::MonsterPositionDecision>(
			{
					.player = player,
					.card = execution::Card{card},
					.candidates = positions
			}
		);
		if (!position.has_value())
		{
			co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid extra deck position");
		}

		co_return domain::make_placement(*location, *position);
	}

	auto SpecialSummonProcedure::place_monster(state::State& state, const state::reference_slot_type card, const domain::AnyMonsterPlacement& placement) noexcept -> domain::Placement
	{
		state::Modify modify{state};
		const auto player = card.get().controller();
		const auto from = card.get().placement();
		if (const auto* main = std::get_if<domain::MonsterPlacement>(&placement))
		{
			modify.move_to_monster(modify.acquire(card), player, {domain::Reason::SUMMON}, *main);
		}
		else
		{
			modify.move_to_extra_monster(modify.acquire(card), {domain::Reason::SUMMON}, std::get<domain::ExtraMonsterPlacement>(placement));
		}

		return from;
	}
}
