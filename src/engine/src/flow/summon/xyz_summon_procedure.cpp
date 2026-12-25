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
		const execution::EffectExecutor& executor,
		const std::span<const domain::CardCode> used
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

		const auto limited = SpecialSummonProcedure::check_script_limit(*script, action.route, source, state::Query{state}, used);
		if (!limited)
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

		return XyzSummonPlan
		{
				.card = source,
				.placement = action.placement,
				.materials = std::move(materials),
				.limit = *limited ? std::optional{action.route} : std::nullopt
		};
	}

	auto XyzSummonProcedure::place(XyzSummonPlan& plan, state::State& state) noexcept -> result_type<SummonPlacement>
	{
		state::Modify modify{state};

		if (!modify.attach_overlays(modify.acquire(plan.card), plan.materials))
		{
			return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid xyz attachment");
		}

		return SummonAttempt
		{
				.card = plan.card,
				.method = domain::SummonMethod::XYZ,
				.from = SpecialSummonProcedure::place_monster(state, plan.card, plan.placement),
				.materials = std::move(plan.materials),
				.limit = plan.limit
		};
	}
}
