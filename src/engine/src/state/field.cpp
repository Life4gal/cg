#include <cg/state/field.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/state/card.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	// ============================================================================
	// PlayerBoard
	// ============================================================================

	auto PlayerBoard::reset() noexcept -> void
	{
		life_points = 0;
		monster_zones.clear();
		spell_trap_zones.clear();
		field_spell_zone.clear();
		deck_zones.clear();
		extra_deck_zones.clear();
		hand_zones.clear();
		graveyard_zones.clear();
		banished_zones.clear();
	}

	// ============================================================================
	// Field
	// ============================================================================

	Field::Field() noexcept = default;

	auto Field::reset() noexcept -> void
	{
		std::ranges::for_each(player_boards_, &PlayerBoard::reset);

		shared_zone_.clear();
	}

	auto Field::select_board(const domain::Player player) const noexcept -> const PlayerBoard&
	{
		LIBASSERT_DEBUG_ASSERT(std::to_underlying(player) < player_boards_.size());
		return player_boards_[std::to_underlying(player)];
	}

	auto Field::select_board(const domain::Player player) noexcept -> PlayerBoard&
	{
		LIBASSERT_DEBUG_ASSERT(std::to_underlying(player) < player_boards_.size());
		return player_boards_[std::to_underlying(player)];
	}

	// ==================================================================================
	// 场地
	// ==================================================================================

	auto Field::player_board(const domain::Player player) const noexcept -> const PlayerBoard&
	{
		return select_board(player);
	}

	auto Field::extra_monster_zone() const noexcept -> const ExtraMonsterZone&
	{
		return shared_zone_;
	}

	auto Field::set_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> value) noexcept -> void
	{
		select_board(player).life_points = value;
	}

	auto Field::life_points(const domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		return select_board(player).life_points;
	}

	auto Field::change_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void
	{
		select_board(player).life_points += delta;
	}

	auto Field::shuffle_deck(const domain::Player player, std::mt19937_64& random) noexcept -> void
	{
		select_board(player).deck_zones.shuffle(random);
	}

	// ============================================================================
	// 区域统计
	// ============================================================================

	auto Field::is_zone_empty(const domain::Zone zone) const noexcept -> bool
	{
		return is_zones_empty(utility::EnumMask{zone});
	}

	auto Field::is_zone_empty(const domain::Player player, const domain::Zone zone) const noexcept -> bool
	{
		return is_zones_empty(player, utility::EnumMask{zone});
	}

	auto Field::is_zones_empty(const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(zones) == 0;
	}

	auto Field::is_zones_empty(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(player, zones) == 0;
	}

	auto Field::count_zone_empty_card(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::MONSTER:
			{
				return board.monster_zones.empty_count();
			}
			case domain::Zone::SPELL_TRAP:
			{
				return board.spell_trap_zones.empty_count();
			}
			case domain::Zone::FIELD_SPELL:
			{
				return board.field_spell_zone.empty() ? 1 : 0;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				return shared_zone_.empty_count();
			}
			case domain::Zone::NOT_EXIST:
			case domain::Zone::DECK:
			case domain::Zone::EXTRA_DECK:
			case domain::Zone::HAND:
			case domain::Zone::GRAVEYARD:
			case domain::Zone::BANISHED:
			case domain::Zone::OVERLAY:
			{
				return 0;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::count_zones_empty_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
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

				return total + count_zone_empty_card(player, zone);
			}
		);
	}

	auto Field::count_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				return 0;
			}
			case domain::Zone::DECK:
			{
				return board.deck_zones.size();
			}
			case domain::Zone::EXTRA_DECK:
			{
				return board.extra_deck_zones.size();
			}
			case domain::Zone::HAND:
			{
				return board.hand_zones.size();
			}
			case domain::Zone::GRAVEYARD:
			{
				return board.graveyard_zones.size();
			}
			case domain::Zone::BANISHED:
			{
				return board.banished_zones.size();
			}
			case domain::Zone::MONSTER:
			{
				return board.monster_zones.total_count();
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				return shared_zone_.total_count();
			}
			case domain::Zone::SPELL_TRAP:
			{
				return board.spell_trap_zones.total_count();
			}
			case domain::Zone::FIELD_SPELL:
			{
				return board.field_spell_zone.empty() ? 0 : 1;
			}
			case domain::Zone::OVERLAY:
			{
				return 0;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::count_zone_card_controlled(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		if (zone == domain::Zone::EXTRA_MONSTER)
		{
			return shared_zone_.total_count(player);
		}

		return count_zone_card(player, zone);
	}

	auto Field::count_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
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

				return total + count_zone_card(player, zone);
			}
		);
	}

	auto Field::count_zones_card_controlled(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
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

				return total + count_zone_card_controlled(player, zone);
			}
		);
	}

	auto Field::count_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return count_zones_card_controlled(domain::Player::FIRST, zones) + count_zones_card_controlled(domain::Player::SECOND, zones);
	}

	// ============================================================================
	// 空位
	// ============================================================================

	namespace
	{
		template<typename InLocationType, typename OutLocationType = InLocationType, typename Columns, typename Zone>
			requires std::is_constructible_v<OutLocationType, InLocationType>
		auto do_collect_empty_zone(const Columns& columns, const Zone& zone, std::vector<OutLocationType>& out) noexcept -> void
		{
			for (const auto column: columns)
			{
				if (const auto* card = zone.select(column);
					card == nullptr)
				{
					out.emplace_back(InLocationType{.column = column});
				}
			}
		}
	}

	auto Field::collect_empty_zone(const domain::Player player, const domain::Zone zone, std::vector<domain::Location>& out) const noexcept -> void
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			case domain::Zone::DECK:
			case domain::Zone::EXTRA_DECK:
			case domain::Zone::HAND:
			case domain::Zone::GRAVEYARD:
			case domain::Zone::BANISHED:
			case domain::Zone::OVERLAY:
			{
				break;
			}
			case domain::Zone::MONSTER:
			{
				do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
				break;
			}
			case domain::Zone::SPELL_TRAP:
			{
				do_collect_empty_zone<domain::SpellTrapLocation>(domain::field_columns, board.spell_trap_zones, out);
				break;
			}
			case domain::Zone::FIELD_SPELL:
			{
				if (board.field_spell_zone.empty())
				{
					out.emplace_back(domain::FieldSpellLocation{});
				}
				break;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
				break;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				break;
			}
		}
	}

	auto Field::collect_empty_zone(const domain::Player player, const domain::Zone zone) const noexcept -> std::vector<domain::Location>
	{
		std::vector<domain::Location> out;
		collect_empty_zone(player, zone, out);
		return out;
	}

	auto Field::collect_empty_zones(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> std::vector<domain::Location>
	{
		std::vector<domain::Location> out;
		for (const auto zone: domain::zones)
		{
			if (zones.contains(zone))
			{
				collect_empty_zone(player, zone, out);
			}
		}
		return out;
	}

	auto Field::collect_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::MonsterLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::MonsterLocation> out;
		do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
		return out;
	}

	auto Field::collect_extra_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::ExtraMonsterLocation>
	{
		std::ignore = player;

		std::vector<domain::ExtraMonsterLocation> out;
		do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
		return out;
	}

	auto Field::collect_any_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::AnyMonsterLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::AnyMonsterLocation> out;
		do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
		do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
		return out;
	}

	auto Field::collect_spell_trap_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::SpellTrapLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::SpellTrapLocation> out;
		do_collect_empty_zone<domain::SpellTrapLocation>(domain::field_columns, board.spell_trap_zones, out);
		return out;
	}

	// ============================================================================
	// 获取区域卡牌实例
	// ============================================================================

	auto Field::collect_zone_card(const domain::Player player, const domain::Zone zone, reference_slots_type& out) const noexcept -> void
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				break;
			}
			case domain::Zone::DECK:
			{
				out.append_range(board.deck_zones.select_all());
				break;
			}
			case domain::Zone::EXTRA_DECK:
			{
				out.append_range(board.extra_deck_zones.select_all());
				break;
			}
			case domain::Zone::HAND:
			{
				out.append_range(board.hand_zones.select_all());
				break;
			}
			case domain::Zone::GRAVEYARD:
			{
				out.append_range(board.graveyard_zones.select_all());
				break;
			}
			case domain::Zone::BANISHED:
			{
				out.append_range(board.banished_zones.select_all());
				break;
			}
			case domain::Zone::MONSTER:
			{
				out.append_range(board.monster_zones.select_all());
				break;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				out.append_range(shared_zone_.select_all(player));
				break;
			}
			case domain::Zone::SPELL_TRAP:
			{
				out.append_range(board.spell_trap_zones.select_all());
				break;
			}
			case domain::Zone::FIELD_SPELL:
			{
				if (const auto* card = board.field_spell_zone.select();
					card != nullptr)
				{
					out.emplace_back(std::ref(*card));
				}
				break;
			}
			case domain::Zone::OVERLAY:
			{
				break;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::collect_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones, reference_slots_type& out) const noexcept -> void
	{
		for (const auto zone: domain::zones)
		{
			if (zones.contains(zone))
			{
				collect_zone_card(player, zone, out);
			}
		}
	}

	auto Field::collect_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> reference_slots_type
	{
		reference_slots_type out;
		collect_zone_card(player, zone, out);
		return out;
	}

	auto Field::collect_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		reference_slots_type out;
		collect_zones_card(player, zones, out);
		return out;
	}

	auto Field::collect_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		auto first = collect_zones_card(domain::Player::FIRST, zones);
		auto second = collect_zones_card(domain::Player::SECOND, zones);

		first.append_range(std::move(second));
		return first;
	}

	// ============================================================================
	// 获取位置卡牌实例
	// ============================================================================

	auto Field::is_location_empty(const domain::Location location) const noexcept -> bool
	{
		return is_location_empty(domain::Player::FIRST, location) && is_location_empty(domain::Player::SECOND, location);
	}

	auto Field::is_location_empty(const domain::Player player, const domain::Location location) const noexcept -> bool
	{
		return select_location_card(player, location) == nullptr;
	}

	auto Field::select_location_card(const domain::Player player, const domain::Location location) const noexcept -> optional_slot_type
	{
		const auto& board = select_board(player);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
					[&](const domain::DeckLocation& l) noexcept -> optional_slot_type
					{
						return &board.deck_zones.select(l.index).get();
					},
					[&](const domain::ExtraDeckLocation& l) noexcept -> optional_slot_type
					{
						return &board.extra_deck_zones.select(l.index).get();
					},
					[&](const domain::HandLocation& l) noexcept -> optional_slot_type
					{
						return &board.hand_zones.select(l.index).get();
					},
					[&](const domain::GraveyardLocation& l) noexcept -> optional_slot_type
					{
						return &board.graveyard_zones.select(l.index).get();
					},
					[&](const domain::BanishedLocation& l) noexcept -> optional_slot_type
					{
						return &board.banished_zones.select(l.index).get();
					},
					[&](const domain::MonsterLocation& l) noexcept -> optional_slot_type
					{
						return board.monster_zones.select(l.column);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> optional_slot_type
					{
						return shared_zone_.select(l.column);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> optional_slot_type
					{
						return board.spell_trap_zones.select(l.column);
					},
					[&](const domain::FieldSpellLocation&) noexcept -> optional_slot_type
					{
						return board.field_spell_zone.select();
					},
					[&](const domain::OverlayLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
			},
			location
		);
	}

	// ============================================================================
	// 卡牌实例位置变换
	// ============================================================================

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::Location location) noexcept -> optional_slot_type
	{
		auto& board = select_board(player);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> optional_slot_type
					{
						board.deck_zones.add_bottom(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> optional_slot_type
					{
						board.extra_deck_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> optional_slot_type
					{
						board.hand_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> optional_slot_type
					{
						board.graveyard_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> optional_slot_type
					{
						board.banished_zones.add(card);
						return nullptr;
					},
					[&](const domain::MonsterLocation& l) noexcept -> optional_slot_type
					{
						return board.monster_zones.exchange(l.column, &card);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> optional_slot_type
					{
						return shared_zone_.exchange(l.column, &card);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> optional_slot_type
					{
						return board.spell_trap_zones.exchange(l.column, &card);
					},
					[&](const domain::FieldSpellLocation&) noexcept -> optional_slot_type
					{
						return board.field_spell_zone.exchange(&card);
					},
					[&](const domain::OverlayLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
			},
			location
		);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyBagLocation location, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		auto& board = select_board(player);

		std::visit(
			utility::Overloaded
			{
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> void
					{
						if (rdp == domain::ReturnDeckPlacement::TOP)
						{
							board.deck_zones.add_top(card);
						}
						else
						{
							board.deck_zones.add_bottom(card);
						}
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> void
					{
						board.extra_deck_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> void
					{
						board.hand_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> void
					{
						board.graveyard_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> void
					{
						board.banished_zones.add(card);
					},
			},
			location
		);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyFieldLocation location) noexcept -> optional_slot_type
	{
		return place(player, card, domain::location_of(location));
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::Placement placement) noexcept -> optional_slot_type
	{
		const auto location = domain::location_of(placement);

		return place(player, card, location);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		const auto location = domain::direct_location_of(placement);

		return place(player, card, location, rdp);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyFieldPlacement placement) noexcept -> optional_slot_type
	{
		const auto location = domain::direct_location_of(placement);

		return place(player, card, location);
	}

	auto Field::remove(const CardInstance& card) noexcept -> bool
	{
		const auto placement = card.placement();
		const auto location = domain::location_of(placement);
		const auto controller = card.controller();

		auto& board = select_board(controller);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> bool
					{
						return true;
					},
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> bool
					{
						return board.deck_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> bool
					{
						return board.extra_deck_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> bool
					{
						return board.hand_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> bool
					{
						return board.graveyard_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> bool
					{
						return board.banished_zones.remove(card);
					},
					[&](const domain::MonsterLocation& l) noexcept -> bool
					{
						return board.monster_zones.exchange(l.column, nullptr);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> bool
					{
						return shared_zone_.exchange(l.column, nullptr);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> bool
					{
						return board.spell_trap_zones.exchange(l.column, nullptr);
					},
					[&]([[maybe_unused]] const domain::FieldSpellLocation& l) noexcept -> bool
					{
						return board.field_spell_zone.exchange(nullptr);
					},
					[&](const domain::OverlayLocation&) noexcept -> bool
					{
						return true;
					},
			},
			location
		);
	}
}
