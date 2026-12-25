#include <cg/flow/summon/link_summon_procedure.hpp>

#include <algorithm>
#include <ranges>

#include <cg/state/query.hpp>
#include <cg/execution/effect_executor.hpp>

namespace cg::flow
{
	auto LinkSummonProcedure::prepare(
		const state::reference_slot_type source,
		const SpecialSummonAction& action,
		SpecialSummonAction::link_materials_type& selection,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor
	) noexcept -> result_type<LinkSummonPlan>
	{
		const auto* script = executor.card_set().find_script(*source.get().code());
		const auto* ref = std::get_if<dsl::SummonProcedureRef>(&action.route);
		if (!script || !ref)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid link source or route");
		}

		const auto* procedure = std::get_if<dsl::LinkProcedure>(script->find_summon(*ref));
		const auto player = source.get().controller();
		if (
			!procedure ||
			action.player != domain::RelativePlayer::SELF ||
			state::zone_of(source) != domain::Zone::EXTRA_DECK ||
			source.get().owner() != player ||
			!state::is_face_down(source) ||
			!executor.state_resolver().effective_contains_subtype(source, domain::CardSubtype::LINK)
		)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid link source or route");
		}

		if (selection.cards.empty() || selection.cards.size() > domain::total_field_columns + domain::total_extra_columns)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid link material count");
		}

		state::reference_slots_type materials{};
		for (const auto handle: selection.cards)
		{
			const auto card = handles.resolve(handle);
			if (!card.has_value())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown link material");
			}

			materials.push_back(*card);
		}

		const auto requirement = execution::LinkSummonRules::build_requirement(source, *procedure, materials, executor.state_resolver(), executor.interpreter());
		const auto& selected = requirement.candidates;
		const auto field = execution::LinkSummonRules::collect_field(state, player, executor.state_resolver());
		// 即使筛选后恰好凑足张数,请求中多提交了不合格素材也必须整组拒绝
		if (selected.size() != materials.size() || !requirement.accepts(field, selected))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid link materials");
		}
		if (domain::position_of(action.placement) != domain::Position::FACE_UP_ATTACK)
		{
			return fail(domain::RejectReason::WRONG_POSITION, "invalid link position");
		}

		if (const auto destinations = field.destinations(selected, requirement.target);
			!std::ranges::contains(destinations, domain::direct_location_of(action.placement)))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unavailable link destination");
		}

		// 以投入前的区域与列固定直接素材和重放输入顺序
		execution::ExtraSummonRules::order_materials(materials);
		for (std::size_t index = 0; index < materials.size(); ++index)
		{
			selection.cards[index] = *handles.handle_of(materials[index]);
		}

		return LinkSummonPlan{LinkSummonPlan::Submission
				{
						.card = source,
						.placement = action.placement,
						.materials = std::move(materials)
				}};
	}

	auto LinkSummonProcedure::choose_target(
		const execution::LinkSummonRules& rules,
		const execution::DecisionDriver& decisions,
		const domain::Player player,
		const state::CardRelation& required
	) noexcept -> execution::Task<std::optional<LinkSummonPlan>>
	{
		const auto targets = rules.available_targets(player, required);
		if (targets.empty())
		{
			co_return std::nullopt;
		}

		const auto cards = targets | std::views::transform(&execution::LinkSummonRules::Target::card) | std::ranges::to<state::reference_slots_type>();
		const auto selected = co_await decisions.ask<execution::CardSelectionDecision>(
			{
					.player = player,
					.kind = execution::CardSelectionKind::OWN_EXTRA_DECK,
					.min = 1,
					.max = 1,
					.candidates = cards,
			}
		);
		if (!selected)
		{
			co_return std::nullopt;
		}

		const auto card = *selected->begin();
		const auto target = std::ranges::find(targets, card, &execution::LinkSummonRules::Target::card);

		co_return LinkSummonPlan{LinkSummonPlan::Choice
				{
						.player = player,
						.required = required,
						.target = state::CardRelation{card},
						.route = target->route
				}};
	}

	auto LinkSummonProcedure::place(
		LinkSummonPlan& plan,
		state::State& state,
		const execution::EffectExecutor& executor,
		const execution::DecisionDriver& decisions,
		execution::PendingEventList& events
	) noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		auto* submitted = std::get_if<LinkSummonPlan::Submission>(&plan.input);
		const auto card = submitted ? submitted->card : std::get<LinkSummonPlan::Choice>(plan.input).target.card();
		state::reference_slots_type materials;
		std::optional<domain::AnyMonsterPlacement> placement;
		if (submitted)
		{
			materials = std::move(submitted->materials);
			placement = submitted->placement;
		}
		else
		{
			const auto& choice = std::get<LinkSummonPlan::Choice>(plan.input);
			if (!choice.required.related() || !choice.target.related())
			{
				co_return SummonSkipped{};
			}

			const execution::LinkSummonRules rules{state, executor.card_set(), executor.state_resolver(), executor.interpreter()};
			const auto selection = rules.build_material_selection(choice.player, {.card = card, .route = choice.route}, choice.required);
			if (!selection.has_value())
			{
				co_return SummonSkipped{};
			}

			const auto indices = co_await decisions.ask<execution::LinkMaterialDecision>({.player = choice.player, .card = card, .selection = *selection});
			if (indices.empty())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid link materials");
			}

			for (const state::Query query{state};
			     const auto index: indices)
			{
				const auto* material = query.select_location_card(choice.player, selection->requirement.candidates[index]);
				if (!material)
				{
					co_return fail(domain::RejectReason::RESOLUTION_FAILED, "missing link material");
				}

				materials.emplace_back(*material);
			}

			execution::ExtraSummonRules::order_materials(materials);
		}

		SpecialSummonProcedure::send_materials(state, materials, domain::Reason::LINK, events);
		if (!placement.has_value())
		{
			const auto player = card.get().controller();
			const auto field = execution::LinkSummonRules::collect_field(state, player, executor.state_resolver());
			const auto slots = field.destinations({}, executor.state_resolver().origin_monster_link_marker(card));
			if (slots.empty())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "no link destination after sending materials");
			}
			const auto location = co_await decisions.ask<execution::MonsterLocationDecision>({.player = player, .card = execution::Card{card}, .candidates = slots});
			if (!location.has_value())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid link destination");
			}

			placement = domain::make_placement(*location, domain::Position::FACE_UP_ATTACK);
		}

		co_return SummonAttempt
		{
				.card = card,
				.method = domain::SummonMethod::LINK,
				.from = SpecialSummonProcedure::place_monster(state, card, *placement),
				.materials = std::move(materials),
				.limit = std::nullopt
		};
	}
}
