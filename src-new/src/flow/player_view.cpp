#include <cg/flow/player_view.hpp>

#include <algorithm>

#include <cg/state/field.hpp>
#include <cg/state/query.hpp>
#include <cg/flow/duel.hpp>

namespace cg::flow
{
	PlayerViewBuilder::PlayerViewBuilder(const domain::Player viewer) noexcept
		: viewer_{viewer} {}

	auto PlayerViewBuilder::viewer() const noexcept -> domain::Player
	{
		return viewer_;
	}

	auto PlayerViewBuilder::build(const Duel& duel, const std::span<const execution::Disclosure> disclosures) noexcept -> PlayerView
	{
		const auto& game_state = duel.state();
		const state::Query query{game_state};

		PlayerView view
		{
				.viewer = viewer_,
				.initialized = duel.initialized(),
				.turn_id = duel.turn().turn_id(),
				.turn_player = duel.turn().turn_player(),
				.phase = duel.turn().phase(),
				.life_points = {query.life_points(domain::Player::FIRST), query.life_points(domain::Player::SECOND)},
				.outcome = duel.outcome(),
				.zones = {},
				.field = {},
				.disclosures = {},
		};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto zone: domain::zones)
			{
				PlayerView::Zone zone_view
				{
						.player = player,
						.zone = zone,
						.count = query.count_zone_card(player, zone),
						.cards = {},
				};

				if ((zone == domain::Zone::HAND && player == viewer_) || zone == domain::Zone::GRAVEYARD || zone == domain::Zone::BANISHED)
				{
					for (const auto card: query.collect_zone_card(player, zone))
					{
						const auto& instance = card.get();
						const auto position = domain::position_of(instance.placement());
						const auto visible =
								zone != domain::Zone::BANISHED ||
								(position.has_value() && domain::is_face_up(instance.placement()));
						const auto identity_visible =
								zone == domain::Zone::GRAVEYARD ||
								zone == domain::Zone::HAND ||
								(zone == domain::Zone::BANISHED && player == viewer_) ||
								visible;

						zone_view.cards.emplace_back(
							PlayerView::Card
							{
									.owner = instance.owner(),
									.controller = instance.controller(),
									.code = identity_visible ? instance.code() : std::nullopt,
									.column = std::nullopt,
									.position = position,
							}
						);
					}
				}

				view.zones.push_back(std::move(zone_view));
			}
		}

		const auto append_slot = [&](
			const std::optional<domain::Player> player,
			const domain::Zone zone,
			const std::optional<domain::FieldColumn> column,
			const state::optional_slot_type instance
		) noexcept -> void
		{
			std::optional<PlayerView::Card> card_view{};
			if (instance != nullptr)
			{
				const auto card = std::cref(*instance);
				const auto& state = card.get();
				const auto handle = duel.handles().handle_of(card);
				const auto position = domain::position_of(state.placement());
				const auto face_up = position.has_value() && domain::is_face_up(state.placement());
				std::optional<domain::CardCode> code{};

				if (face_up)
				{
					code = state.code();
					if (code && handle)
					{
						known_field_cards_.insert_or_assign(
							*handle,
							KnownCard
							{
									.code = *code,
									.controller = state.controller(),
									.zone = zone,
									.column = column,
									.generation = state.state().generation,
									.move_provenance = state.move_provenance(),
							}
						);
					}
				}
				else if (handle)
				{
					if (const auto known = known_field_cards_.find(*handle); known != known_field_cards_.end())
					{
						if (
							known->second.zone == zone &&
							known->second.controller == state.controller() &&
							known->second.column == column &&
							known->second.generation == state.state().generation &&
							known->second.move_provenance == state.move_provenance()
						)
						{
							code = known->second.code;
						}
						else
						{
							known_field_cards_.erase(known);
						}
					}
				}

				card_view.emplace(
					PlayerView::Card
					{
							.owner = state.owner(),
							.controller = state.controller(),
							.code = code,
							.column = column,
							.position = position,
					}
				);
			}

			view.field.push_back(PlayerView::FieldSlot{.player = player, .zone = zone, .column = column, .card = card_view});
		};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (std::size_t index = 0; index < domain::total_field_columns; ++index)
			{
				const auto column = static_cast<domain::FieldColumn>(index);
				append_slot(player, domain::Zone::MONSTER, column, query.select_location_card(player, domain::MonsterLocation{.column = column}));
				append_slot(player, domain::Zone::SPELL_TRAP, column, query.select_location_card(player, domain::SpellTrapLocation{.column = column}));
			}

			append_slot(player, domain::Zone::FIELD_SPELL, std::nullopt, query.select_location_card(player, domain::FieldSpellLocation{}));
		}

		const auto extra_monsters = query.collect_zone_card(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER);
		for (const auto column: {domain::FieldColumn::EX1, domain::FieldColumn::EX2})
		{
			const auto found = std::ranges::find_if(
				extra_monsters,
				[column](const state::reference_slot_type card) noexcept -> bool
				{
					return domain::column_of(card.get().placement()) == column;
				}
			);

			append_slot(std::nullopt, domain::Zone::EXTRA_MONSTER, column, found == extra_monsters.end() ? nullptr : &found->get());
		}

		std::erase_if(
			known_field_cards_,
			[&](const std::map<Handle, KnownCard>::value_type& entry) noexcept -> bool
			{
				const auto card = duel.handles().resolve(entry.first);
				return !card || !state::is_field_zone(card->get());
			}
		);

		for (const auto& disclosure: disclosures)
		{
			if (disclosure.viewers.contains(viewer_))
			{
				view.disclosures.push_back(disclosure);
			}
		}

		return view;
	}

	auto PlayerViewBuilder::reset() noexcept -> void
	{
		known_field_cards_.clear();
	}
}
