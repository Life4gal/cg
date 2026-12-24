#include <cg/execution/summon/link_summon_rules.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>

namespace cg::execution
{
	auto LinkSummonRules::collect_field(const state::State& state, const domain::Player player, const CardStateResolver& resolver) noexcept -> LinkField
	{
		const state::Query query{state};

		LinkField result{player};
		for (const auto side: {player, domain::opponent_of(player)})
		{
			for (const auto card: query.collect_zones_card(side, domain::monster_zones))
			{
				const auto slot = ExtraSummonRules::slot_of(card);
				const auto controller = card.get().controller();
				const auto link_markers = state::is_face_up(card) ? resolver.origin_link_marker(card) : LinkField::markers_type{};

				result.add(slot, controller, link_markers);
			}
		}

		return result;
	}

	auto LinkSummonRules::build_requirement(
		const state::reference_slot_type source,
		const dsl::LinkProcedure& procedure,
		const std::span<const state::reference_slot_type> candidates,
		const CardStateResolver& resolver,
		const Interpreter& interpreter
	) noexcept -> LinkRequirement
	{
		const auto player = source.get().controller();
		const auto target = resolver.origin_link_marker(source);
		LinkRequirement result
		{
				.target = target,
				.min_materials = procedure.min_materials,
				.max_materials = procedure.max_materials.value_or(static_cast<LinkRequirement::size_type>(target.size())),
				.candidates = {}
		};

		for (const auto card: candidates)
		{
			if (const auto* monster = resolver.origin_monster(card);
				!ExtraSummonRules::eligible_material(card, player, resolver) ||
				!monster || monster->cannot_be_link_material ||
				resolver.contains_card_subtype(card, domain::CardSubtype::TOKEN_MONSTER) ||
				resolver.contains_card_subtype(card, domain::CardSubtype::PENDULUM)
			)
			{
				continue;
			}

			Context context{player, source};
			context.mode = InvokeMode::DRY_RUN;

			const auto value = interpreter.evaluate_scoped(procedure.material, card, context);
			if (!value.has_value())
			{
				continue;
			}

			if (const auto* allowed = std::get_if<Boolean>(&*value);
				!allowed || !*allowed)
			{
				continue;
			}

			result.candidates.push_back(ExtraSummonRules::slot_of(card));
		}

		return result;
	}
}
