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

	auto Query::get_card_state(const CardInstance& card) const noexcept -> const CardState&
	{
		// 静默诸如`将成员函数设为static`的提示/警告
		std::ignore = this;

		return card.state();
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

	auto Query::can_use(const CardInstance& card, const dsl::Effect& effect) const noexcept -> bool
	{
		if (!effect.usage.has_value())
		{
			return true;
		}

		const auto data = get_data();
		const auto& card_state = get_card_state(card);

		for (const auto kind: effect.usage->persistent_kinds())
		{
			const auto used = [&]() noexcept -> dsl::UsageRestriction::size_type
			{
				if (!dsl::is_name_scoped(kind))
				{
					const auto it = std::ranges::find_if(
						card_state.effect_uses,
						[&effect, kind](const EffectUse& use) noexcept -> bool
						{
							return use.effect == effect.index && use.kind == kind;
						}
					);

					// 没记录过?
					if (it == card_state.effect_uses.end())
					{
						return 0;
					}

					return it->count;
				}

				const auto code = card.code();
				if (!code.has_value())
				{
					return 0;
				}
				const auto controller = card.controller();

				// FIXME(OPT): 将共享效果的实例互相关联可以减少查询次数
				return std::ranges::fold_left(
					data.instances.get(),
					dsl::UsageRestriction::size_type{0},
					[&effect, kind, code, controller](dsl::UsageRestriction::size_type total, const CardInstance& instance) noexcept -> dsl::UsageRestriction::size_type
					{
						// 卡名维度的键是"卡密 + 使用时的玩家"
						if (instance.code() != code)
						{
							return total;
						}

						std::ranges::for_each(
							instance.effect_uses(),
							[&effect, kind, controller, &total](const EffectUse& use) noexcept -> void
							{
								if (use.effect == effect.index && use.kind == kind && use.user == controller)
								{
									total += use.count;
								}
							}
						);

						return total;
					}
				);
			}();

			if (used >= effect.usage->count)
			{
				return false;
			}
		}

		return true;
	}

	auto Query::set_this_turn(const reference_slot_type card) const noexcept -> bool
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();
		const auto& card_state = get_card_state(card);

		return
				// 被盖放
				card_state.move_provenance.reason.contains(domain::Reason::SET) &&
				// 本回合移动
				card_state.move_provenance.turn_id == turn_id;
	}

	auto Query::effects_negated(const CardInstance& card) const noexcept -> bool
	{
		const auto data = get_data();
		const auto& lingering_modifiers = data.lingering_modifiers.get();

		return std::ranges::any_of(
			lingering_modifiers,
			[&card](const LingeringModifier& entry) noexcept -> bool
			{
				return entry.primitive == dsl::Primitive::NEGATE_EFFECTS && entry.target == card;
			}
		);
	}

	auto Query::cannot_activate_effects(const CardInstance& card) const noexcept -> bool
	{
		const auto data = get_data();
		const auto& lingering_modifiers = data.lingering_modifiers.get();

		return std::ranges::any_of(
			lingering_modifiers,
			[&card](const LingeringModifier& entry) noexcept -> bool
			{
				return entry.primitive == dsl::Primitive::CANNOT_ACTIVATE_EFFECTS && entry.target == card;
			}
		);
	}

	auto Query::has_state(const CardInstance& card, const dsl::StateKey key) const noexcept -> bool
	{
		const auto& card_state = get_card_state(card);

		return std::ranges::contains(card_state.script_states, key, &ScriptStatePerCard::key);
	}

	auto Query::state(const CardInstance& card, const dsl::StateKey key) const noexcept -> ScriptStatePerCard::value_type
	{
		const auto& card_state = get_card_state(card);

		const auto it = std::ranges::find(card_state.script_states, key, &ScriptStatePerCard::key);
		if (it == card_state.script_states.end())
		{
			return 0;
		}

		const auto* value = std::get_if<ScriptStatePerCard::value_type>(&it->payload);
		if (value == nullptr)
		{
			return 0;
		}

		return *value;
	}

	auto Query::state_card(const CardInstance& card, const dsl::StateKey key, const CardInstance& target) const noexcept -> bool
	{
		const auto& card_state = get_card_state(card);

		const auto it = std::ranges::find(card_state.script_states, key, &ScriptStatePerCard::key);
		if (it == card_state.script_states.end())
		{
			return false;
		}

		const auto* ref = std::get_if<reference_slot_type>(&it->payload);
		if (ref == nullptr)
		{
			return false;
		}

		return *ref == target;
	}

	auto Query::turn_id() const noexcept -> domain::TurnId
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		return turn_id;
	}

	auto Query::hidden_data() const noexcept -> const HiddenData&
	{
		const auto data = get_data();

		return data.hidden_data.get();
	}

	auto Query::player_states() const noexcept -> const std::array<ScriptStatePerPlayerList, 2>&
	{
		const auto data = get_data();

		return data.player_states.get();
	}

	auto Query::has_player_state(const domain::Player player, const dsl::StateKey key) const noexcept -> bool
	{
		const auto& data = get_data();
		const auto& player_states = data.player_states.get();
		const auto& player_state = player_states[std::to_underlying(player)];

		return std::ranges::contains(player_state, key, &ScriptStatePerPlayer::key);
	}

	auto Query::player_state(const domain::Player player, const dsl::StateKey key) const noexcept -> ScriptStatePerPlayer::value_type
	{
		const auto& data = get_data();
		const auto& player_states = data.player_states.get();
		const auto& player_state = player_states[std::to_underlying(player)];

		const auto it = std::ranges::find(player_state, key, &ScriptStatePerPlayer::key);
		if (it == player_state.end())
		{
			return 0;
		}

		return it->value;
	}

	auto Query::lingering_modifiers() const noexcept -> const LingeringModifierList&
	{
		const auto& data = get_data();

		return data.lingering_modifiers.get();
	}

	auto Query::limited_special_summons() const noexcept -> const State::summon_limits_type&
	{
		const auto& data = get_data();

		return data.limited_special_summons.get();
	}

	auto Query::used_summon_procedure(const domain::Player player, const domain::CardCode code) const noexcept -> bool
	{
		const auto& summons = limited_special_summons();
		const auto& summon = summons[std::to_underlying(player)];

		return std::ranges::contains(summon, code);
	}

	auto Query::life_points(const domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		return field.life_points(player);
	}

	auto Query::players_without_life_points() const noexcept -> utility::EnumMask<domain::Player>
	{
		utility::EnumMask<domain::Player> players{};
		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			if (const auto lp = life_points(player);
				lp <= 0)
			{
				players.add_with(player);
			}
		}

		return players;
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

	auto Query::is_zone_full(const domain::Player player, const domain::Zone zone) const noexcept -> bool
	{
		return count_zone_empty_card(player, zone) == 0;
	}

	auto Query::is_zone_full(const domain::Zone zone) const noexcept -> bool
	{
		return is_zone_full(domain::Player::FIRST, zone) && is_zone_full(domain::Player::SECOND, zone);
	}

	auto Query::is_zones_full(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_empty_card(player, zones) == 0;
	}

	auto Query::is_zones_full(const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_empty_card(domain::Player::FIRST, zones) == 0 && count_zones_empty_card(domain::Player::SECOND, zones) == 0;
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

		return field.count_zone_card_controlled(player, zone) + count_hidden_card(player, zone);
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

		return field.count_zones_card_controlled(player, zones) + count_hidden_card(player, zones);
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

	auto Query::deck_peek(const domain::Player player, const size_type count) const noexcept -> PeekDeckResult
	{
		const auto data = get_data();
		const auto& field = data.field.get();
		const auto& player_board = field.player_board(player);
		const auto& deck_zones = player_board.deck_zones;

		return deck_zones.peek(count);
	}

	auto Query::deck_top(const domain::Player player) const noexcept -> optional_slot_type
	{
		const auto data = get_data();
		const auto& field = data.field.get();
		const auto& player_board = field.player_board(player);
		const auto& deck_zones = player_board.deck_zones;

		return deck_zones.top();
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
