#include <cg/flow/summon/synchro_summon_procedure.hpp>

#include <algorithm>
#include <array>
#include <ranges>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/flow/summon/special_summon_procedure.hpp>

namespace cg::flow
{
	auto SynchroSummonProcedure::order_materials(state::reference_slots_type& materials) noexcept -> void
	{
		// 调整居首,非调整按投入前区域和列固定顺序,点选顺序不影响墓地和重放
		std::ranges::sort(
			materials.begin() + 1,
			materials.end(),
			{},
			[](const state::reference_slot_type card) noexcept -> auto
			{
				return std::pair{state::zone_of(card), domain::column_of(card.get().placement())};
			}
		);
	}

	auto SynchroSummonProcedure::select_materials(
		const execution::SynchroSummonRules& rules,
		const execution::DecisionDriver& decisions,
		const SynchroSummonPlan::Choice& choice
	) noexcept -> execution::Task<result_type<state::reference_slots_type>>
	{
		// 清链可能改变资格,选定实例失效时不能换同名卡
		if (!choice.required.related() || !choice.target.related())
		{
			co_return state::reference_slots_type{};
		}

		const auto player = choice.player;
		const auto card = choice.target.card();
		const auto selection = rules.build_material_selection(player, {.card = card, .route = choice.route}, choice.required);
		if (!selection)
		{
			co_return state::reference_slots_type{};
		}

		const auto indices = co_await decisions.ask<execution::SynchroMaterialDecision>(
			{
					.player = player,
					.card = card,
					.selection = *selection
			}
		);
		if (indices.empty())
		{
			co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid synchro materials");
		}

		const state::Query query{rules.state_};

		state::reference_slots_type materials;
		for (const auto index: indices)
		{
			const auto& slot = selection->requirement.candidates[index].location;
			const auto* material = query.select_location_card(player, slot);
			if (!material)
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "missing synchro material");
			}

			materials.emplace_back(*material);
		}

		order_materials(materials);
		co_return materials;
	}

	auto SynchroSummonProcedure::send_materials(state::State& state, const state::reference_slots_type& materials, execution::PendingEventList& events) noexcept -> void
	{
		state::Modify modify{state};

		const auto first = events.size();
		for (const auto material: materials)
		{
			modify.move_to_graveyard(modify.acquire(material), {domain::Reason::SYNCHRO});
			events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, material);
		}

		events.group_from(first);
	}

	auto SynchroSummonProcedure::prepare(
		const state::reference_slot_type source,
		const SpecialSummonAction& action,
		SpecialSummonAction::synchro_materials_type& selection,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor
	) noexcept -> result_type<SynchroSummonPlan>
	{
		const auto* script = executor.card_set().find_script(*source.get().code());
		const auto* ref = std::get_if<dsl::SummonProcedureRef>(&action.route);
		if (script == nullptr || ref == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid synchro source or route");
		}

		const auto* procedure = std::get_if<dsl::SynchroProcedure>(script->find_summon(*ref));
		const auto player = source.get().controller();
		if (
			!procedure ||
			action.player != domain::RelativePlayer::SELF ||
			state::zone_of(source) != domain::Zone::EXTRA_DECK ||
			source.get().owner() != player ||
			!state::is_face_down(source) ||
			!executor.state_resolver().contains_card_subtype(source, domain::CardSubtype::SYNCHRO)
		)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid synchro source or route");
		}

		const auto tuner = handles.resolve(selection.tuner);
		if (!tuner.has_value() || selection.non_tuners.empty() || selection.non_tuners.size() >= domain::total_field_columns + domain::total_extra_columns)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid synchro materials");
		}

		state::reference_slots_type materials{*tuner};
		for (const auto handle: selection.non_tuners)
		{
			const auto card = handles.resolve(handle);
			if (!card)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown synchro material");
			}

			materials.push_back(*card);
		}

		const auto requirement = execution::SynchroSummonRules::build_requirement(source, *procedure, materials, executor.state_resolver(), executor.interpreter());
		if (requirement.candidates.size() != materials.size())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "ineligible synchro material");
		}

		execution::SynchroRequirement::locations_type selected{};
		for (const auto& candidate: requirement.candidates)
		{
			selected.push_back(candidate.location);
		}

		if (!requirement.accepts(selected))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid synchro combination");
		}

		if (const auto position = domain::position_of(action.placement);
			position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::WRONG_POSITION, "invalid synchro position");
		}

		if (const auto destinations = execution::SynchroSummonRules::collect_field_occupancy(state, player).destinations(selected);
			!std::ranges::contains(destinations, domain::direct_location_of(action.placement)))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unavailable synchro destination");
		}

		// 主动请求写入记录时已经需要稳定的素材顺序
		order_materials(materials);
		for (std::size_t index = 1; index < materials.size(); ++index)
		{
			selection.non_tuners[index - 1] = *handles.handle_of(materials[index]);
		}

		return SynchroSummonPlan{SynchroSummonPlan::Submission
				{
						.card = source,
						.placement = action.placement,
						.materials = std::move(materials)
				}};
	}

	auto SynchroSummonProcedure::choose_target(
		const execution::SynchroSummonRules& rules,
		const execution::DecisionDriver& decisions,
		const domain::Player player,
		const state::CardRelation& required
	) noexcept -> execution::Task<std::optional<SynchroSummonPlan>>
	{
		if (!required.related())
		{
			co_return std::nullopt;
		}

		const auto targets = rules.available_targets(player, required);
		if (targets.empty())
		{
			co_return std::nullopt;
		}

		const auto cards = targets | std::views::transform(&execution::SynchroSummonRules::Target::card) | std::ranges::to<state::reference_slots_type>();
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
		const auto target = std::ranges::find(targets, card, &execution::SynchroSummonRules::Target::card);
		co_return SynchroSummonPlan{SynchroSummonPlan::Choice
				{
						.player = player,
						.required = required,
						.target = state::CardRelation{card},
						.route = target->route
				}};
	}

	auto SynchroSummonProcedure::place(
		SynchroSummonPlan& plan,
		state::State& state,
		const execution::EffectExecutor& executor,
		const execution::DecisionDriver& decisions,
		execution::PendingEventList& events
	) noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		auto* submitted = std::get_if<SynchroSummonPlan::Submission>(&plan.input);
		const auto card = submitted ? submitted->card : std::get<SynchroSummonPlan::Choice>(plan.input).target.card();

		state::reference_slots_type materials;
		std::optional<domain::AnyMonsterPlacement> placement;
		if (submitted)
		{
			materials = std::move(submitted->materials);
			placement = submitted->placement;
		}
		else
		{
			const auto& choice = std::get<SynchroSummonPlan::Choice>(plan.input);
			const execution::SynchroSummonRules rules{state, executor.card_set(), executor.state_resolver(), executor.interpreter()};
			auto selected = co_await select_materials(rules, decisions, choice);
			if (!selected)
			{
				co_return std::unexpected{std::move(selected.error())};
			}
			if (selected->empty())
			{
				co_return SummonSkipped{};
			}

			materials = *std::move(selected);
		}

		send_materials(state, materials, events);
		events.break_effect(events.size());

		// 主动提交已按腾位后的局面检查过落点,效果后必须等素材实际离场再询问
		if (!placement)
		{
			const auto player = card.get().controller();
			const auto slots = execution::SynchroSummonRules::collect_field_occupancy(state, player).destinations({});
			if (slots.empty())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "no synchro destination after sending materials");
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
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid synchro destination");
			}

			constexpr std::array positions{domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE};
			const auto position = co_await decisions.ask<execution::MonsterPositionDecision>(
				{
						.player = player,
						.card = execution::Card{card},
						.candidates = positions
				}
			);
			if (!position)
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid synchro position");
			}

			placement = domain::make_placement(*location, *position);
		}

		co_return SummonAttempt
		{
				.card = card,
				.method = domain::SummonMethod::SYNCHRO,
				.from = SpecialSummonProcedure::place_monster(state, card, *placement),
				.materials = std::move(materials),
				.limit = std::nullopt
		};
	}
}
