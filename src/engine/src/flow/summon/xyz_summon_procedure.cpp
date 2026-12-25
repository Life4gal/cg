#include <cg/flow/summon/xyz_summon_procedure.hpp>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/execution/summon/xyz_summon_rules.hpp>

namespace cg::flow
{
	auto XyzSummonProcedure::prepare(
		const state::reference_slot_type source,
		const SpecialSummonAction& action,
		SpecialSummonAction::xyz_materials_type& selection,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor
	) noexcept -> result_type<XyzSummonPlan>
	{
		const auto* script = executor.card_set().find_script(*source.get().code());
		const auto* ref = std::get_if<dsl::SummonProcedureRef>(&action.route);
		if (!script || !ref)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid xyz source or route");
		}

		const auto* procedure = std::get_if<dsl::XyzProcedure>(script->find_summon(*ref));
		const auto player = source.get().controller();
		if (
			!procedure ||
			action.player != domain::RelativePlayer::SELF ||
			state::zone_of(source) != domain::Zone::EXTRA_DECK ||
			source.get().owner() != player ||
			!state::is_face_down(source) ||
			!executor.state_resolver().effective_contains_subtype(source, domain::CardSubtype::XYZ)
		)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid xyz source or route");
		}

		const auto limited = SpecialSummonProcedure::check_script_limit(*script, action.route, source, state);
		if (!limited.has_value())
		{
			return std::unexpected{limited.error()};
		}

		if (selection.cards.empty() || selection.cards.size() > domain::total_field_columns + domain::total_extra_columns)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid xyz material count");
		}

		state::reference_slots_type materials{};
		for (const auto handle: selection.cards)
		{
			const auto card = handles.resolve(handle);
			if (!card.has_value())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown xyz material");
			}

			materials.push_back(*card);
		}

		const auto requirement = execution::XyzSummonRules::build_requirement(source, *procedure, materials, executor.state_resolver(), executor.interpreter());
		const auto& selected = requirement.candidates;
		// 即使筛选后恰好凑足张数,请求中多提交了不合格素材也必须整组拒绝
		if (selected.size() != materials.size() || !requirement.accepts(selected))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid xyz materials");
		}
		if (const auto position = domain::position_of(action.placement);
			position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::WRONG_POSITION, "invalid xyz position");
		}

		if (const auto destinations = execution::ExtraSummonRules::collect_field_occupancy(state, player).destinations(selected);
			!std::ranges::contains(destinations, domain::direct_location_of(action.placement)))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unavailable xyz destination");
		}

		// 以投入前的区域与列固定直接素材和重放输入顺序
		execution::ExtraSummonRules::order_materials(materials);
		for (std::size_t index = 0; index < materials.size(); ++index)
		{
			selection.cards[index] = *handles.handle_of(materials[index]);
		}

		return XyzSummonPlan{XyzSummonPlan::Submission
				{
						.card = source,
						.placement = action.placement,
						.materials = std::move(materials),
						.limit = *limited ? std::optional{action.route} : std::nullopt
				}};
	}

	auto XyzSummonProcedure::choose_target(
		const execution::XyzSummonRules& rules,
		const execution::DecisionDriver& decisions,
		const domain::Player player
	) noexcept -> execution::Task<std::optional<XyzSummonPlan>>
	{
		const auto targets = rules.available_targets(player);
		if (targets.empty())
		{
			co_return std::nullopt;
		}

		const auto selected = co_await decisions.ask<execution::CardSelectionDecision>(
			{
					.player = player,
					.kind = execution::CardSelectionKind::OWN_EXTRA_DECK,
					.min = 1,
					.max = 1,
					.candidates = targets
			}
		);
		if (!selected)
		{
			co_return std::nullopt;
		}

		co_return XyzSummonPlan{XyzSummonPlan::Choice
				{
						.player = player,
						.target = state::CardRelation{*selected->begin()}
				}};
	}

	auto XyzSummonProcedure::place(
		XyzSummonPlan& plan,
		state::State& state,
		const execution::EffectExecutor& executor,
		const execution::DecisionDriver& decisions
	) noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		auto* submitted = std::get_if<XyzSummonPlan::Submission>(&plan.input);
		const auto card = submitted ? submitted->card : std::get<XyzSummonPlan::Choice>(plan.input).target.card();
		state::reference_slots_type materials;
		std::optional<domain::AnyMonsterPlacement> placement;
		std::optional<dsl::SpecialSummonRoute> limit;
		if (submitted)
		{
			materials = std::move(submitted->materials);
			placement = submitted->placement;
			limit = submitted->limit;
		}
		else
		{
			const auto& choice = std::get<XyzSummonPlan::Choice>(plan.input);
			if (!choice.target.related())
			{
				co_return SummonSkipped{};
			}

			const auto player = choice.player;
			const execution::XyzSummonRules rules{state, executor.card_set(), executor.state_resolver(), executor.interpreter()};
			const auto procedures = rules.available_procedures(player, card);
			if (procedures.empty())
			{
				co_return SummonSkipped{};
			}

			const auto* selected = &procedures.front();
			if (procedures.size() > 1)
			{
				const auto index = co_await decisions.ask<execution::XyzProcedureDecision>(
					{
							.player = player,
							.card = card,
							.candidates = procedures
					}
				);
				if (!index.has_value())
				{
					co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid xyz procedure");
				}

				selected = &procedures[*index];
			}

			const auto indices = co_await decisions.ask<execution::XyzMaterialDecision>(
				{
						.player = player,
						.card = card,
						.route = selected->route,
						.selection = selected->selection
				}
			);
			if (indices.empty())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid xyz materials");
			}

			for (const state::Query query{state};
			     const auto index: indices)
			{
				const auto* material = query.select_location_card(player, selected->selection.requirement.candidates[index]);
				if (!material)
				{
					co_return fail(domain::RejectReason::RESOLUTION_FAILED, "missing xyz material");
				}

				materials.emplace_back(*material);
			}

			execution::ExtraSummonRules::order_materials(materials);
			const auto& script = *executor.card_set().find_script(selected->route.code);
			if (dsl::limited_per_turn(script.summons[selected->route.index]))
			{
				limit = selected->route;
			}
		}

		if (state::Modify modify{state};
			!modify.attach_overlays(modify.acquire(card), materials))
		{
			co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid xyz attachment");
		}

		if (!placement.has_value())
		{
			auto chosen = co_await SpecialSummonProcedure::choose_extra_placement(state, card, decisions);
			if (!chosen.has_value())
			{
				co_return std::unexpected{std::move(chosen.error())};
			}

			placement = *chosen;
		}

		co_return SummonAttempt
		{
				.card = card,
				.method = domain::SummonMethod::XYZ,
				.from = SpecialSummonProcedure::place_monster(state, card, *placement),
				.materials = std::move(materials),
				.limit = limit
		};
	}
}
