#include <cg/flow/special_summon_procedure.hpp>

#include <algorithm>

#include <cg/state/query.hpp>
#include <cg/execution/effect_executor.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] auto slot_of(const state::reference_slot_type card) noexcept -> domain::AnyMonsterLocation
		{
			const auto column = *domain::column_of(card.get().placement());
			if (state::zone_of(card) == domain::Zone::EXTRA_MONSTER)
			{
				return domain::ExtraMonsterLocation{column};
			}

			return domain::MonsterLocation{column};
		}

		[[nodiscard]] auto occupied(const state::State& state, const domain::Player player) noexcept -> execution::ExtraSummonField
		{
			const state::Query query{state};

			execution::ExtraSummonField result{};
			for (const auto card: query.collect_zone_card(player, domain::Zone::MONSTER))
			{
				result.main.add_with(*domain::column_of(card.get().placement()));
			}

			for (const auto column: domain::extra_columns)
			{
				if (const auto* card = query.select_location_card(player, domain::ExtraMonsterLocation{column}))
				{
					if (const auto controller = card->controller();
						controller == player)
					{
						result.own_extra.add_with(column);
					}
					else
					{
						result.other_extra.add_with(column);
					}
				}
			}

			return result;
		}
	}

	auto SpecialSummonProcedure::prepare_synchro(
		const state::reference_slot_type source,
		const SpecialSummonAction& action,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor
	) noexcept -> result_type<SpecialSummonProcedure>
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

		const auto& selection = std::get<SpecialSummonAction::synchro_materials_type>(action.parameters);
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

		const auto requirement = synchro_requirement(source, *procedure, materials, executor);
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

		if (const auto destinations = occupied(state, player).destinations(selected);
			!std::ranges::contains(destinations, domain::direct_location_of(action.placement)))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unavailable synchro destination");
		}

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

		return SpecialSummonProcedure
		{
				.card = source,
				.placement = action.placement,
				.method = domain::SummonMethod::SYNCHRO,
				.limit = std::nullopt,
				.preparation = std::move(materials),
		};
	}

	auto SpecialSummonProcedure::synchro_requirement(
		const state::reference_slot_type source,
		const dsl::SynchroProcedure& procedure,
		const std::span<const state::reference_slot_type> candidates,
		const execution::EffectExecutor& executor
	) noexcept -> execution::SynchroRequirement
	{
		const auto& resolver = executor.state_resolver();
		const auto player = source.get().controller();

		execution::SynchroRequirement requirement
		{
				.level = resolver.origin_level(source),
				.min_non_tuners = procedure.min_non_tuners,
				.max_non_tuners = procedure.max_non_tuners,
				.candidates = {},
		};

		for (const auto card: candidates)
		{
			if (
				!state::is_monster_zone(card) ||
				!state::is_face_up(card) ||
				card.get().controller() != player ||
				!card.get().code() ||
				!resolver.contains_card_type(card, domain::CardType::MONSTER)
			)
			{
				continue;
			}

			// 阶级和连接值不是等级,暂不支持衍生物消失、灵摆改道及旧叠放素材清算
			const auto tags = resolver.card_subtypes(card);
			if (
				!tags.intersect({domain::CardSubtype::XYZ, domain::CardSubtype::LINK, domain::CardSubtype::PENDULUM, domain::CardSubtype::TOKEN_MONSTER}).empty() ||
				!card.get().overlays().empty()
			)
			{
				continue;
			}

			const auto level = resolver.level(card);
			if (!level || level >= requirement.level)
			{
				continue;
			}

			execution::Context context{player, source};
			context.mode = execution::InvokeMode::DRY_RUN;

			const auto tuner = tags.contains(domain::CardSubtype::TUNER);
			const auto value = executor.interpreter().evaluate_scoped(tuner ? procedure.tuner : procedure.non_tuner, card, context);
			if (!value.has_value())
			{
				continue;
			}

			if (const auto* allowed = std::get_if<execution::Boolean>(&*value);
				!allowed || !*allowed)
			{
				continue;
			}

			requirement.candidates.push_back({.location = slot_of(card), .level = level, .tuner = tuner});
		}

		return requirement;
	}
}
