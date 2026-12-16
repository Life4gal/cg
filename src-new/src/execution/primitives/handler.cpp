#include <cg/execution/primitive/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>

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

			write(dsl::Primitive::IS_CODE, &is_code);
			write(dsl::Primitive::IS_CARD_TYPE, &is_card_type);
			write(dsl::Primitive::ORIGIN_IS_CARD_TYPE, &origin_is_card_type);
			write(dsl::Primitive::IS_CARD_SUBTYPE, &is_card_subtype);
			write(dsl::Primitive::ORIGIN_IS_CARD_SUBTYPE, &origin_is_card_subtype);
			write(dsl::Primitive::IS_ATTRIBUTE, &is_attribute);
			write(dsl::Primitive::ORIGIN_IS_ATTRIBUTE, &origin_is_attribute);
			write(dsl::Primitive::IS_RACE, &is_race);
			write(dsl::Primitive::ORIGIN_IS_RACE, &origin_is_race);
			write(dsl::Primitive::IS_ARCHETYPE, &is_archetype);
			write(dsl::Primitive::ORIGIN_IS_ARCHETYPE, &origin_is_archetype);
			write(dsl::Primitive::IS_LEVEL, &is_level);
			write(dsl::Primitive::ORIGIN_IS_LEVEL, &origin_is_level);
			write(dsl::Primitive::CAN_CHANGE_TO_FACE_DOWN, &can_change_to_face_down);
			write(dsl::Primitive::IS_IN_ZONE, &is_in_zone);
			write(dsl::Primitive::IS_FACE_UP, &is_face_up);
			write(dsl::Primitive::SENT_TO_GRAVEYARD_THIS_TURN, &sent_to_graveyard_this_turn);
			write(dsl::Primitive::SUMMONED_FROM_HAND, &summoned_from_hand);
			write(dsl::Primitive::LEVEL, &level);
			write(dsl::Primitive::ORIGIN_LEVEL, &origin_level);
			write(dsl::Primitive::ATTACK, &attack);
			write(dsl::Primitive::ORIGIN_ATTACK, &origin_attack);
			write(dsl::Primitive::DEFENSE, &defense);
			write(dsl::Primitive::ORIGIN_DEFENSE, &origin_defense);
			write(dsl::Primitive::THIS_CARD, &this_card);
			write(dsl::Primitive::CANDIDATE_CARD, &candidate_card);
			write(dsl::Primitive::EVENT_CARD, &event_card);
			write(dsl::Primitive::EVENT_CARDS, &event_cards);
			write(dsl::Primitive::EVENT_AMOUNT, &event_amount);
			write(dsl::Primitive::EVENT_PLAYER, &event_player);
			write(dsl::Primitive::GROUP_SIZE, &group_size);
			write(dsl::Primitive::SOLE_CARD, &sole_card);
			write(dsl::Primitive::EQUIPPED_CARD, &equipped_card);

			write(dsl::Primitive::FIND_CARDS, &find_cards);
			write(dsl::Primitive::EXISTS_MATCHING, &exists_matching);
			// write(dsl::Primitive::PICK_COST, &pick);
			// write(dsl::Primitive::PICK_TARGET, &pick);
			// write(dsl::Primitive::PICK_RESOLUTION, &pick);

			write(dsl::Primitive::DISCARD, &discard);
			write(dsl::Primitive::REVEAL, &reveal);
			write(dsl::Primitive::SEND_TO_GRAVEYARD, &send_to_graveyard);
			write(dsl::Primitive::RETURN_TO_DECK, &return_to_deck);
			write(dsl::Primitive::RELEASE, &release);
			write(dsl::Primitive::DRAW, &draw);
			write(dsl::Primitive::ADD_TO_HAND, &add_to_hand);
			write(dsl::Primitive::BANISH, &banish);
			write(dsl::Primitive::CHANGE_POSITION, &change_position);

			write(dsl::Primitive::HAS_FREE_MAIN_MONSTER_ZONE, &has_free_main_monster_zone);
			write(dsl::Primitive::MEETS_REVIVE_LIMIT, &meets_revive_limit);
			write(dsl::Primitive::GRANT_NORMAL_SUMMON, &grant_normal_summon);
			// write(dsl::Primitive::SPECIAL_SUMMON, &special_summon);
			// write(dsl::Primitive::RITUAL_SUMMON, &ritual_summon);
			write(dsl::Primitive::NEGATE_SUMMON, &negate_summon);

			write(dsl::Primitive::CHAIN_EXISTS, &chain_exists);
			write(dsl::Primitive::CHAIN_IS_CARD_ACTIVATION, &chain_is_card_activation);
			write(dsl::Primitive::DESTROY, &destroy);
			write(dsl::Primitive::NEGATE_ACTIVATION, &negate_activation);
			write(dsl::Primitive::NEGATE_ACTIVATION_AND_DESTROY, &negate_activation_and_destroy);
			write(dsl::Primitive::NEGATE_EFFECT, &negate_effect);
			write(dsl::Primitive::NEGATE_EFFECT_AND_DESTROY, &negate_effect_and_destroy);
			write(dsl::Primitive::CHANGE_ATTACK_TARGET, &change_attack_target);
			write(dsl::Primitive::NEGATE_ATTACK, &negate_attack);

			write(dsl::Primitive::EFFECT_DAMAGE, &effect_damage);
			write(dsl::Primitive::RECOVER_LIFE, &recover_life);
			write(dsl::Primitive::PAY_LIFE, &pay_life);
			write(dsl::Primitive::PAY_HALF_LIFE, &pay_half_life);

			write(dsl::Primitive::HAS_STATE, &has_state);
			write(dsl::Primitive::STATE, &card_state);
			write(dsl::Primitive::STATE_CARD, &state_card);
			write(dsl::Primitive::HAS_PLAYER_STATE, &has_player_state);
			write(dsl::Primitive::PLAYER_STATE, &player_state);
			write(dsl::Primitive::SET_STATE, &set_state);
			write(dsl::Primitive::SET_STATE_CARD, &set_state_card);
			write(dsl::Primitive::SET_PLAYER_STATE, &set_player_state);
			write(dsl::Primitive::GRANT_NUMERIC_PROPERTY, &grant_numeric_property);
			write(dsl::Primitive::NEGATE_EFFECTS, &negate_effects);
			write(dsl::Primitive::CANNOT_ACTIVATE_EFFECTS, &cannot_activate_effects);
			write(dsl::Primitive::PREVENT_ATTACK_THIS_TURN, &prevent_attack_this_turn);

			return result;
		}();
	}

	auto find_handler(const dsl::Primitive primitive) noexcept -> handler_type*
	{
		const auto index = std::to_underlying(primitive);
		return index < handlers.size() ? handlers[index] : nullptr;
	}

	auto find_interactive_handler(const dsl::Primitive primitive) noexcept -> interactive_handler_type*
	{
		switch (primitive)
		{
			case dsl::Primitive::PICK_COST:
			case dsl::Primitive::PICK_TARGET:
			case dsl::Primitive::PICK_RESOLUTION:
			{
				return &pick;
			}
			case dsl::Primitive::SPECIAL_SUMMON:
			{
				return &special_summon;
			}
			case dsl::Primitive::RITUAL_SUMMON:
			{
				return &ritual_summon;
			}
			default:
				return nullptr;
		}
	}

	auto finish_action(const dsl::ActionCall& action, Value& value, const state::State& state, const Context& context) noexcept -> StatementResult
	{
		// 脚本只读实抽数
		// 未抽足者随本环返回,本环仍可按实抽数继续处理
		if (action.primitive == dsl::Primitive::DRAW)
		{
			const auto [drawn, insufficient] = std::get<DrawResult>(value);
			value = Integer{drawn};

			return {StatementFlow::CONTINUE, {.losers = insufficient, .reason = domain::WinReason::DECK_OUT}};
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return {};
		}

		// 同一次效果伤害先处理所有玩家,双方LP同时归零时保留双方败北的结果
		if (action.primitive == dsl::Primitive::EFFECT_DAMAGE)
		{
			const state::Query query{state};
			if (const auto losers = query.players_without_life_points();
				!losers.empty())
			{
				return {StatementFlow::RETURN, {.losers = losers, .reason = domain::WinReason::LIFE_POINTS}};
			}
		}

		// 只有实际取对象的绑定需要跨越建链和结算保存关联
		if (action.primitive == dsl::Primitive::PICK_TARGET && action.binding.has_value())
		{
			value = Targets{std::get<Group>(value)};
		}

		return {};
	}
}
