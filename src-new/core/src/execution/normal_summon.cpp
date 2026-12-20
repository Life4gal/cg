#include <cg/execution/normal_summon.hpp>

#include <algorithm>
#include <ranges>
#include <utility>

#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>

namespace cg::execution
{
	namespace
	{
		// 不能通过通常召唤出场的怪兽子类型(召唤手续另算)
		constexpr utility::EnumMask special_summon_only_subtypes
		{
				domain::CardSubtype::FUSION,
				domain::CardSubtype::RITUAL,
				domain::CardSubtype::SPECIAL_SUMMON,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::LINK,
				domain::CardSubtype::TOKEN_MONSTER,
				domain::CardSubtype::TRAP_MONSTER,
		};

		// 从cards里取k个的全部组合(k很小:上级祭品最多2)
		[[nodiscard]] auto combinations(const state::reference_slots_type& cards, const std::size_t k) noexcept -> NormalSummonRules::material_sets_type
		{
			NormalSummonRules::material_sets_type result{};

			if (cards.size() < k)
			{
				return result;
			}

			std::vector mask(cards.size(), false);
			std::ranges::fill_n(mask.begin(), static_cast<std::ptrdiff_t>(k), true);

			do
			{
				state::reference_slots_type combo{};
				combo.reserve(k);

				for (std::size_t i = 0; i < mask.size(); ++i)
				{
					if (mask[i])
					{
						combo.push_back(cards[i]);
					}
				}

				result.push_back(std::move(combo));
			} while (std::ranges::prev_permutation(mask).found);

			return result;
		}
	}

	auto NormalSummonRules::tribute_source_of(const state::reference_slot_type card) const noexcept -> std::optional<domain::SummonMaterialSource>
	{
		const auto zone = state::zone_of(card);
		const auto controller = card.get().controller();

		if (zone == domain::Zone::MONSTER || zone == domain::Zone::EXTRA_MONSTER)
		{
			return controller == player_
				       ? domain::SummonMaterialSource::FIELD
				       : domain::SummonMaterialSource::OPPONENT_FIELD;
		}

		if (zone == domain::Zone::HAND)
		{
			return domain::SummonMaterialSource::HAND;
		}

		if (zone == domain::Zone::GRAVEYARD)
		{
			return domain::SummonMaterialSource::GRAVEYARD;
		}

		return std::nullopt;
	}

	NormalSummonRules::NormalSummonRules(const state::State& state, const CardStateResolver& resolver, const domain::Player player) noexcept
		: state_{state},
		  resolver_{resolver},
		  player_{player} {}

	auto NormalSummonRules::eligible(const state::reference_slot_type card) const noexcept -> bool
	{
		return
				card.get().controller() == player_ &&
				state::zone_of(card) == domain::Zone::HAND &&
				resolver_.get().origin_is_monster_card(card) &&
				!resolver_.get().contains_card_subtypes(card, special_summon_only_subtypes);
	}

	auto NormalSummonRules::can_place(const domain::FieldColumn column, const std::span<const state::reference_slot_type> tributes) const noexcept -> bool
	{
		if (!std::ranges::contains(domain::field_columns, column))
		{
			return false;
		}

		const state::Query query{state_};
		const auto* occupant = query.select_location_card(player_, domain::MonsterLocation{.column = column});
		return occupant == nullptr || std::ranges::contains(tributes, std::cref(*occupant));
	}

	auto NormalSummonRules::accepts_tributes(const state::reference_slot_type card, const std::span<const state::reference_slot_type> tributes) const noexcept -> bool
	{
		utility::EnumMask<domain::SummonMaterialSource> sources{};
		for (const auto [index, tribute]: tributes | std::views::enumerate)
		{
			const auto source = tribute_source_of(tribute);
			if (!source || tribute == card || std::ranges::contains(tributes.first(index), tribute))
			{
				return false;
			}

			sources.add_with(*source);
		}

		return std::ranges::any_of(
			resolver_.get().normal_summon_requirements(player_, card),
			[&](const NormalSummonRequirement& requirement) noexcept -> bool
			{
				return requirement.tributes == tributes.size() && sources.subtract(requirement.sources).empty();
			}
		);
	}

	auto NormalSummonRules::material_sets(const state::reference_slot_type card) const noexcept -> material_sets_type
	{
		const state::Query query{state_};

		material_sets_type result{};
		for (const auto& requirement: resolver_.get().normal_summon_requirements(player_, card))
		{
			if (requirement.tributes == 0)
			{
				result.emplace_back();
				continue;
			}

			state::reference_slots_type pool{};
			if (requirement.sources.contains(domain::SummonMaterialSource::FIELD))
			{
				pool = query.collect_zones_card(player_, domain::monster_zones);
			}
			if (requirement.sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD))
			{
				pool.append_range(query.collect_zones_card(domain::opponent_of(player_), domain::monster_zones));
			}

			result.append_range(combinations(pool, requirement.tributes) | std::views::as_rvalue);
		}
		return result;
	}

	auto NormalSummonRules::legal_material_sets(const state::reference_slot_type card) const noexcept -> material_sets_type
	{
		if (!eligible(card))
		{
			return {};
		}

		const state::Query query{state_};

		auto sets = material_sets(card);
		if (query.is_zone_full(player_, domain::Zone::MONSTER))
		{
			// 满场时至少要解放一只占用自己主怪兽区的怪兽
			std::erase_if(
				sets,
				[&](const auto& tributes) noexcept
				{
					return std::ranges::none_of(
						domain::field_columns,
						[&](const auto column) noexcept
						{
							return this->can_place(column, tributes);
						}
					);
				}
			);
		}

		return sets;
	}
}
