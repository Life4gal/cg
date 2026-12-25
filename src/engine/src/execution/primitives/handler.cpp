#include <cg/execution/handler.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		// 静态修饰由CardStateResolver读取,不参与调用分派
		constexpr auto handlers = [] noexcept -> std::array<handler_type*, dsl::vocabulary_table.size()>
		{
			std::array<handler_type*, dsl::vocabulary_table.size()> result{};
			const auto write = [&result](const dsl::Primitive primitive, handler_type* handler) noexcept -> void
			{
				result[std::to_underlying(primitive)] = handler;
			};

			// ---------------- PREDICATE ----------------

			write(dsl::Primitive::CAN_CHANGE_TO_FACE_DOWN, &can_change_to_face_down);
			write(dsl::Primitive::CAN_LINK_SUMMON, &can_link_summon);
			write(dsl::Primitive::CAN_NORMAL_SUMMON, &can_normal_summon);
			write(dsl::Primitive::CAN_SYNCHRO_SUMMON, &can_synchro_summon);
			write(dsl::Primitive::CAN_XYZ_SUMMON, &can_xyz_summon);
			write(dsl::Primitive::HAS_DEFENSE, &has_defense);
			write(dsl::Primitive::HAS_FREE_MAIN_MONSTER_ZONE, &has_free_main_monster_zone);
			write(dsl::Primitive::HAS_LEVEL, &has_level);
			write(dsl::Primitive::HAS_PLAYER_STATE, &has_player_state);
			write(dsl::Primitive::HAS_STATE, &has_state);
			write(dsl::Primitive::IS_ARCHETYPE, &is_archetype);
			write(dsl::Primitive::IS_ATTRIBUTE, &is_attribute);
			write(dsl::Primitive::IS_CARD_SUBTYPE, &is_card_subtype);
			write(dsl::Primitive::IS_CARD_TYPE, &is_card_type);
			write(dsl::Primitive::IS_CODE, &is_code);
			write(dsl::Primitive::IS_FACE_UP, &is_face_up);
			write(dsl::Primitive::IS_IN_ZONE, &is_in_zone);
			write(dsl::Primitive::IS_LEVEL, &is_level);
			write(dsl::Primitive::IS_PRINTED_UNKNOWN, &is_printed_unknown);
			write(dsl::Primitive::IS_RACE, &is_race);
			write(dsl::Primitive::MEETS_REVIVE_LIMIT, &meets_revive_limit);
			write(dsl::Primitive::ORIGIN_HAS_DEFENSE, &origin_has_defense);
			write(dsl::Primitive::ORIGIN_HAS_LEVEL, &origin_has_level);
			write(dsl::Primitive::ORIGIN_IS_ARCHETYPE, &origin_is_archetype);
			write(dsl::Primitive::ORIGIN_IS_ATTRIBUTE, &origin_is_attribute);
			write(dsl::Primitive::ORIGIN_IS_CARD_SUBTYPE, &origin_is_card_subtype);
			write(dsl::Primitive::ORIGIN_IS_CARD_TYPE, &origin_is_card_type);
			write(dsl::Primitive::ORIGIN_IS_LEVEL, &origin_is_level);
			write(dsl::Primitive::ORIGIN_IS_RACE, &origin_is_race);
			write(dsl::Primitive::SENT_TO_GRAVEYARD_THIS_TURN, &sent_to_graveyard_this_turn);
			write(dsl::Primitive::STATE_CARD, &state_card);
			write(dsl::Primitive::SUMMONED_FROM_HAND, &summoned_from_hand);

			// ---------------- QUERY ----------------

			write(dsl::Primitive::ATTACK, &attack);
			write(dsl::Primitive::CANDIDATE_CARD, &candidate_card);
			write(dsl::Primitive::CHAIN_ACTIVATION_IS_NEGATABLE, &chain_activation_is_negatable);
			write(dsl::Primitive::CHAIN_EXISTS, &chain_exists);
			write(dsl::Primitive::CHAIN_IS_CARD_ACTIVATION, &chain_is_card_activation);
			write(dsl::Primitive::DEFENSE, &defense);
			write(dsl::Primitive::EQUIPPED_CARD, &equipped_card);
			write(dsl::Primitive::EVENT_AMOUNT, &event_amount);
			write(dsl::Primitive::EVENT_CARD, &event_card);
			write(dsl::Primitive::EVENT_CARDS, &event_cards);
			write(dsl::Primitive::EVENT_PLAYER, &event_player);
			write(dsl::Primitive::EXISTS_MATCHING, &exists_matching);
			write(dsl::Primitive::FIND_CARDS, &find_cards);
			write(dsl::Primitive::GROUP_SIZE, &group_size);
			write(dsl::Primitive::LEVEL, &level);
			write(dsl::Primitive::ORIGIN_ATTACK, &origin_attack);
			write(dsl::Primitive::ORIGIN_DEFENSE, &origin_defense);
			write(dsl::Primitive::ORIGIN_LEVEL, &origin_level);
			write(dsl::Primitive::OVERLAY_COUNT, &overlay_count);
			write(dsl::Primitive::PLAYER_STATE, &player_state);
			write(dsl::Primitive::PRINTED_ATTACK, &printed_attack);
			write(dsl::Primitive::PRINTED_DEFENSE, &printed_defense);
			write(dsl::Primitive::PRINTED_LEVEL, &printed_level);
			write(dsl::Primitive::PRINTED_RANK, &printed_rank);
			write(dsl::Primitive::SOLE_CARD, &sole_card);
			write(dsl::Primitive::STATE, &card_state);
			write(dsl::Primitive::SUMMON_MATERIAL_COUNT, &summon_material_count);
			write(dsl::Primitive::THIS_CARD, &this_card);

			// ---------------- SELECT ----------------

			// write(dsl::Primitive::PICK_COST, &pick_cost);
			// write(dsl::Primitive::PICK_RESOLUTION, &pick_resolution);
			// write(dsl::Primitive::PICK_TARGET, &pick_target);

			// ---------------- ACTION ----------------

			write(dsl::Primitive::ADD_TO_HAND, &add_to_hand);
			write(dsl::Primitive::BANISH, &banish);
			write(dsl::Primitive::CANNOT_ACTIVATE_EFFECTS, &cannot_activate_effects);
			write(dsl::Primitive::CHANGE_ATTACK_TARGET, &change_attack_target);
			write(dsl::Primitive::CHANGE_POSITION, &change_position);
			write(dsl::Primitive::DESTROY, &destroy);
			write(dsl::Primitive::DISCARD, &discard);
			write(dsl::Primitive::GRANT_BASE_NUMERIC_PROPERTY, &grant_base_numeric_property);
			write(dsl::Primitive::GRANT_NORMAL_SUMMON, &grant_normal_summon);
			write(dsl::Primitive::GRANT_NUMERIC_PROPERTY, &grant_numeric_property);
			write(dsl::Primitive::LINK_SUMMON_AFTER_RESOLUTION, &link_summon_after_resolution);
			write(dsl::Primitive::NEGATE_ACTIVATION, &negate_activation);
			write(dsl::Primitive::NEGATE_ACTIVATION_AND_DESTROY, &negate_activation_and_destroy);
			write(dsl::Primitive::NEGATE_ATTACK, &negate_attack);
			write(dsl::Primitive::NEGATE_EFFECT, &negate_effect);
			write(dsl::Primitive::NEGATE_EFFECT_AND_DESTROY, &negate_effect_and_destroy);
			write(dsl::Primitive::NEGATE_EFFECTS, &negate_effects);
			write(dsl::Primitive::NEGATE_SUMMON, &negate_summon);
			write(dsl::Primitive::PAY_HALF_LIFE, &pay_half_life);
			write(dsl::Primitive::PAY_LIFE, &pay_life);
			write(dsl::Primitive::PREVENT_ATTACK_THIS_TURN, &prevent_attack_this_turn);
			write(dsl::Primitive::RECOVER_LIFE, &recover_life);
			write(dsl::Primitive::RELEASE, &release);
			write(dsl::Primitive::RETURN_TO_DECK, &return_to_deck);
			write(dsl::Primitive::REVEAL, &reveal);
			write(dsl::Primitive::SEND_TO_GRAVEYARD, &send_to_graveyard);
			write(dsl::Primitive::SET_PLAYER_STATE, &set_player_state);
			write(dsl::Primitive::SET_STATE, &set_state);
			write(dsl::Primitive::SET_STATE_CARD, &set_state_card);
			write(dsl::Primitive::SHUFFLE_DECK, &shuffle_deck);
			write(dsl::Primitive::SYNCHRO_SUMMON_AFTER_RESOLUTION, &synchro_summon_after_resolution);
			write(dsl::Primitive::XYZ_SUMMON_AFTER_RESOLUTION, &xyz_summon_after_resolution);

			return result;
		}();
	}

	auto find_handler(const dsl::Primitive primitive) noexcept -> handler_type*
	{
		const auto index = std::to_underlying(primitive);
		return index < handlers.size() ? handlers[index] : nullptr;
	}

	// 会改变语句控制流或产生败方的动作,额外接收本条语句的处理结果
	auto find_action_handler(const dsl::Primitive primitive) noexcept -> action_handler_type*
	{
		switch (primitive)
		{
			case dsl::Primitive::DRAW:
			{
				return &draw;
			}
			case dsl::Primitive::EFFECT_DAMAGE:
			{
				return &effect_damage;
			}
			default:
			{
				return nullptr;
			}
		}
	}

	auto find_interactive_handler(const dsl::Primitive primitive) noexcept -> interactive_handler_type*
	{
		switch (primitive)
		{
			case dsl::Primitive::PICK_COST:
			{
				return &pick_cost;
			}
			case dsl::Primitive::PICK_RESOLUTION:
			{
				return &pick_resolution;
			}
			case dsl::Primitive::PICK_TARGET:
			{
				return &pick_target;
			}
			case dsl::Primitive::DETACH_OVERLAY:
			{
				return &detach_overlay;
			}
			case dsl::Primitive::RITUAL_SUMMON:
			{
				return &ritual_summon;
			}
			case dsl::Primitive::SPECIAL_SUMMON:
			{
				return &special_summon;
			}
			default:
			{
				return nullptr;
			}
		}
	}
}
