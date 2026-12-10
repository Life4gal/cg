#include <cg/state/query.hpp>

#include <algorithm>
#include <ranges>

#include <libassert/assert.hpp>

namespace cg::state
{
	auto Query::get_data() const noexcept -> State::QueryData
	{
		return State::QueryData{state_};
	}

	auto Query::count_hidden_card(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		if (const auto viewer = state_.get().viewer();
			!viewer.has_value() || *viewer == player)
		{
			// 服务端没有未知信息
			// 查询自己没有未知信息
			return 0;
		}

		const auto data = get_data();
		const auto& hidden_data = data.hidden_data.get();

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				return 0;
			}
			case domain::Zone::DECK:
			{
				return hidden_data.opponent_deck;
			}
			case domain::Zone::EXTRA_DECK:
			{
				return hidden_data.opponent_extra_deck;
			}
			case domain::Zone::HAND:
			{
				return hidden_data.opponent_hand;
			}
			case domain::Zone::GRAVEYARD:
			{
				return 0;
			}
			case domain::Zone::BANISHED:
			{
				return hidden_data.opponent_banished;
			}
			case domain::Zone::MONSTER:
			case domain::Zone::EXTRA_MONSTER:
			case domain::Zone::SPELL_TRAP:
			case domain::Zone::FIELD_SPELL:
			{
				return 0;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Query::count_hidden_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return std::ranges::fold_left(
			domain::zones,
			size_type{0},
			[this, player, zones](const size_type total, const domain::Zone zone) noexcept -> size_type
			{
				if (!zones.contains(zone))
				{
					return total;
				}

				return total + count_hidden_card(player, zone);
			}
		);
	}

	Query::Query(const State& state) noexcept
		: state_{state} {}

	auto Query::test_player_board(const domain::Player player) const noexcept -> const PlayerBoard&
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.player_board(player);
	}

	auto Query::instances() const noexcept -> reference_slots_type
	{
		const auto data = get_data();
		const auto& instances = data.instances.get();

		return instances | std::ranges::to<reference_slots_type>();
	}

	auto Query::hidden_data() const noexcept -> const HiddenData&
	{
		const auto data = get_data();

		return data.hidden_data.get();
	}

	auto Query::turn_id() const noexcept -> domain::TurnId
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		return turn_id;
	}

	auto Query::life_points(const domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.life_points(player);
	}

	auto Query::is_zone_empty(const domain::Player player, const domain::Zone zone) const noexcept -> bool
	{
		return count_zone_card(player, zone) == 0;
	}

	auto Query::is_zone_empty(const domain::Zone zone) const noexcept -> bool
	{
		return is_zone_empty(domain::Player::FIRST, zone) && is_zone_empty(domain::Player::SECOND, zone);
	}

	auto Query::is_zones_empty(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(player, zones) == 0;
	}

	auto Query::is_zones_empty(const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(zones) == 0;
	}

	auto Query::count_zone_empty_card(const domain::Player player, const domain::Zone zone) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zone_empty_card(player, zone);
	}

	auto Query::count_zones_empty_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zones_empty_card(player, zones);
	}

	auto Query::count_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zone_card(player, zone) + count_hidden_card(player, zone);
	}

	auto Query::count_zone_card_controlled(const domain::Player player, const domain::Zone zone) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zone_card_controlled(player, zone);
	}

	auto Query::count_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zones_card(player, zones) + count_hidden_card(player, zones);
	}

	auto Query::count_zones_card_controlled(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zones_card_controlled(player, zones);
	}

	auto Query::count_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.count_zones_card(zones) + count_hidden_card(domain::Player::FIRST, zones) + count_hidden_card(domain::Player::SECOND, zones);
	}

	auto Query::collect_empty_zone(const domain::Player player, const domain::Zone zone) const noexcept -> std::vector<domain::Location>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_empty_zone(player, zone);
	}

	auto Query::collect_empty_zones(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> std::vector<domain::Location>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_empty_zones(player, zones);
	}

	auto Query::collect_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::MonsterLocation>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_monster_empty_zone(player);
	}

	auto Query::collect_extra_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::ExtraMonsterLocation>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_extra_monster_empty_zone(player);
	}

	auto Query::collect_any_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::AnyMonsterLocation>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_any_monster_empty_zone(player);
	}

	auto Query::collect_spell_trap_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::SpellTrapLocation>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_spell_trap_empty_zone(player);
	}

	auto Query::collect_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> reference_slots_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_zone_card(player, zone);
	}

	auto Query::collect_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_zones_card(player, zones);
	}

	auto Query::collect_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.collect_zones_card(zones);
	}

	auto Query::is_location_empty(const domain::Location location) const noexcept -> bool
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.is_location_empty(location);
	}

	auto Query::is_location_empty(const domain::Player player, const domain::Location location) const noexcept -> bool
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.is_location_empty(player, location);
	}

	auto Query::select_location_card(const domain::Player player, const domain::Location location) const noexcept -> optional_slot_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.select_location_card(player, location);
	}
}
