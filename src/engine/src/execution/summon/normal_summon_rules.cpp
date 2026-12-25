#include <cg/execution/summon/normal_summon_rules.hpp>

#include <algorithm>
#include <array>
#include <ranges>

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

	auto normal_summon_tribute(const domain::Player player, const state::reference_slot_type card) noexcept -> NormalSummonTribute
	{
		return
		{
				.controller = card.get().controller() == player ? domain::RelativePlayer::SELF : domain::RelativePlayer::OPPONENT,
				.zone = state::zone_of(card),
				.column = domain::column_of(card.get().placement()),
		};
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

	NormalSummonRules::NormalSummonRules(const state::State& state, const CardStateResolver& resolver, const domain::Player player) noexcept
		: state_{state},
		  resolver_{resolver},
		  player_{player} {}

	auto NormalSummonRules::eligible(const state::reference_slot_type card) const noexcept -> bool
	{
		return
				card.get().controller() == player_ &&
				state::zone_of(card) == domain::Zone::HAND &&
				resolver_.get().origin_monster_kind(card) &&
				!resolver_.get().effective_contains_any_subtypes(card, special_summon_only_subtypes);
	}

	auto NormalSummonRules::check_placement(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const std::span<const state::reference_slot_type> tributes
	) const noexcept -> result_type
	{
		if (!std::ranges::contains(domain::field_columns, column) || tributes.size() > NormalSummonTribute::max_count)
		{
			return std::unexpected{domain::RejectReason::INVALID_TARGET};
		}

		const state::Query query{state_};

		std::array<NormalSummonTribute, NormalSummonTribute::max_count> positions{};
		const auto selected = std::span{positions}.first(tributes.size());
		for (const auto [index, tribute]: tributes | std::views::enumerate)
		{
			// 格位只描述位置,先确保该实例确实占据本局对应的怪兽区
			if (const auto& instance = tribute.get();
				!state::is_monster_zone(instance) || query.select_location_card(instance.controller(), domain::location_of(instance.placement())) != &instance)
			{
				return std::unexpected{domain::RejectReason::INVALID_TARGET};
			}

			selected[index] = normal_summon_tribute(player_, tribute);
		}

		if (const auto accepts = [selected](const NormalSummonRequirement& requirement) noexcept -> bool
			{
				return requirement.accepts(selected);
			};
			std::ranges::none_of(resolver_.get().normal_summon_requirements(player_, card), accepts))
		{
			return std::unexpected{domain::RejectReason::INVALID_TARGET};
		}

		if (const auto occupied = !query.is_location_empty(player_, domain::MonsterLocation{column});
			!can_place_normal_summon(column, occupied, selected))
		{
			return std::unexpected{domain::RejectReason::ZONE_OCCUPIED};
		}

		return {};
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
			const auto frees_column = [this](const state::reference_slot_type tribute) noexcept -> bool
			{
				return normal_summon_tribute(player_, tribute).released_column().has_value();
			};

			std::erase_if(
				sets,
				[&](const auto& tributes) noexcept
				{
					return std::ranges::none_of(tributes, frees_column);
				}
			);
		}

		return sets;
	}
}
