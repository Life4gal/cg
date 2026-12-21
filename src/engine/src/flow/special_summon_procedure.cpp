#include <cg/flow/special_summon_procedure.hpp>

#include <algorithm>
#include <ranges>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/effect_executor.hpp>

namespace cg::flow
{
	auto SpecialSummonProcedure::prepare(
		const SpecialSummonAction& action,
		const domain::Player player,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor,
		const std::span<const domain::CardCode> used
	) noexcept -> result_type<SpecialSummonProcedure>
	{
		using enum domain::RejectReason;

		const auto source = handles.resolve(action.card);
		if (!source.has_value() || !source->get().code())
		{
			return fail(INVALID_TARGET, "unknown special summon handle");
		}
		if (source->get().controller() != player)
		{
			return fail(NOT_YOUR_TURN, "not your card");
		}

		const auto* script = executor.card_set().find_script(*source->get().code());
		const auto* spec = script ? script->find_special_summon(action.route) : nullptr;
		if (!spec || action.inputs.size() != spec->inputs.size() || !executor.state_resolver().contains_card_type(*source, domain::CardType::MONSTER))
		{
			return fail(INVALID_TARGET, "invalid special summon route or inputs");
		}

		const state::Query query{state};

		std::optional<dsl::SpecialSummonRoute> limit;
		domain::SummonMethod method;
		if (const auto* rule = std::get_if<dsl::SummonProcedureRef>(&action.route))
		{
			method = domain::SummonMethod::RULE_SPECIAL;
			if (std::get<dsl::RuleSpecialProcedure>(script->summons[rule->index]).once_per_turn)
			{
				if (std::ranges::contains(used, rule->code))
				{
					return fail(ALREADY_PERFORMED, "special summon limit reached");
				}

				limit = action.route;
			}
		}
		else
		{
			method = domain::SummonMethod::EFFECT_SPECIAL;
			const auto& effect = script->effects[std::get<dsl::EffectRef>(action.route).index];

			if (query.effects_negated(*source) && !effect.properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT))
			{
				return fail(CANNOT_ACTIVATE, "special summon effect negated");
			}
			if (!query.can_use(*source, effect))
			{
				return fail(ALREADY_PERFORMED, "effect usage limit reached");
			}

			if (effect.usage)
			{
				limit = action.route;
			}
		}

		// 当前自身手续只支持出场到己方主怪兽区,额外卡组另有素材与落点规则
		const auto* destination = std::get_if<domain::MonsterPlacement>(&action.placement);
		if (action.player != domain::RelativePlayer::SELF || !destination || !std::ranges::contains(domain::field_columns, destination->column) ||
		    state::is_field_zone(*source) || state::zone_of(*source) == domain::Zone::EXTRA_DECK)
		{
			return fail(INVALID_TARGET, "invalid special summon location");
		}
		if (destination->position != domain::Position::FACE_UP_ATTACK &&
		    (destination->position != domain::Position::FACE_UP_DEFENSE || executor.state_resolver().contains_card_subtype(*source, domain::CardSubtype::LINK)))
		{
			return fail(WRONG_POSITION, "invalid special summon position");
		}
		if (!query.is_location_empty(player, domain::MonsterLocation{destination->column}))
		{
			return fail(ZONE_OCCUPIED, "special summon zone occupied");
		}

		std::vector<execution::Group> inputs;
		inputs.reserve(action.inputs.size());
		for (const auto& group: action.inputs)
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
		auto bindings = interpreter.bind_special_summon(action.route, player, *source, inputs);
		if (!bindings)
		{
			return fail(INVALID_TARGET, "special summon requirements not met");
		}

		if (!spec->cost.empty())
		{
			execution::Context trial{player, *source};
			trial.mode = execution::InvokeMode::DRY_RUN;
			trial.frame = *bindings;
			if (!interpreter.execute(spec->cost, trial))
			{
				return fail(INVALID_TARGET, "cannot pay special summon cost");
			}
		}

		return SpecialSummonProcedure
		{
				.card = *source,
				.placement = *destination,
				.method = method,
				.limit = limit,
				.cost = spec->cost,
				.frame = *std::move(bindings),
		};
	}

	auto SpecialSummonProcedure::place(state::State& state, const execution::EffectExecutor& executor, execution::EventWindowList& windows) noexcept -> result_type<domain::Placement>
	{
		const auto player = card.get().controller();
		if (!cost.get().empty())
		{
			execution::Context context{player, card};
			context.frame = std::move(frame);
			context.mode = execution::InvokeMode::PAY_COST;

			if (!executor.interpreter().execute(cost, context))
			{
				return fail(domain::RejectReason::RESOLUTION_FAILED, "special summon payment failed");
			}

			windows.append_range(context.pending_events | std::views::as_rvalue);
		}

		state::Modify modify{state};

		const auto from = card.get().placement();
		modify.move_to_monster(modify.acquire(card), player, {domain::Reason::SUMMON}, placement);

		return from;
	}
}
