#include <cg/execution/summon/extra_summon_rules.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>

namespace cg::execution
{
	auto ExtraSummonRules::slot_of(const state::reference_slot_type card) noexcept -> domain::AnyMonsterLocation
	{
		const auto column = *domain::column_of(card.get().placement());
		if (state::zone_of(card) == domain::Zone::EXTRA_MONSTER)
		{
			return domain::ExtraMonsterLocation{column};
		}

		return domain::MonsterLocation{column};
	}

	auto ExtraSummonRules::collect_field_occupancy(const state::State& state, const domain::Player player) noexcept -> ExtraSummonField
	{
		const state::Query query{state};

		ExtraSummonField result{};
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

	auto ExtraSummonRules::eligible_material(const state::reference_slot_type card, const domain::Player player, const CardStateResolver& resolver) noexcept -> bool
	{
		return
				state::is_monster_zone(card) &&
				state::is_face_up(card) &&
				card.get().controller() == player &&
				card.get().code().has_value() &&
				resolver.effective_contains_kind(card, domain::CardType::MONSTER);
	}

	auto ExtraSummonRules::order_materials(const std::span<state::reference_slot_type> materials) noexcept -> void
	{
		std::ranges::sort(
			materials,
			{},
			[](const state::reference_slot_type card) noexcept -> std::pair<domain::Zone, std::optional<domain::FieldColumn>>
			{
				return std::pair{state::zone_of(card), state::column_of(card)};
			}
		);
	}
}
