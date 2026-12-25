#include <cg/flow/summon/link_summon_procedure.hpp>

#include <cg/execution/effect_executor.hpp>
#include <cg/execution/summon/link_summon_rules.hpp>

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

		return LinkSummonPlan
		{
				.card = source,
				.placement = action.placement,
				.materials = std::move(materials)
		};
	}

	auto LinkSummonProcedure::place(LinkSummonPlan& plan, state::State& state, execution::PendingEventList& events) noexcept -> result_type<SummonPlacement>
	{
		SpecialSummonProcedure::send_materials(state, plan.materials, domain::Reason::LINK, events);

		return SummonAttempt
		{
				.card = plan.card,
				.method = domain::SummonMethod::LINK,
				.from = SpecialSummonProcedure::place_monster(state, plan.card, plan.placement),
				.materials = std::move(plan.materials),
				.limit = std::nullopt
		};
	}
}
