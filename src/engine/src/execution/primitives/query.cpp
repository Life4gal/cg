#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/card_state_resolver.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	auto is_code(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_CODE);

		const auto* card = call.argument<Card>(0);
		const auto* code = call.argument<Integer>(1);
		if (card == nullptr || code == nullptr)
		{
			return std::nullopt;
		}

		const auto expected = static_cast<domain::CardCode>(
			static_cast<std::underlying_type_t<domain::CardCode>>(*code)
		);
		return Boolean{call.card_state_resolver.get().effective_contains_code(*card, expected)};
	}

	auto is_card_type(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_CARD_TYPE);

		const auto* card = call.argument<Card>(0);
		const auto* kind = call.argument<Integer>(1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		const auto result = call.card_state_resolver.get().effective_contains_kind(*card, value);
		return Boolean{result};
	}

	auto origin_is_card_type(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_CARD_TYPE);

		const auto* card = call.argument<Card>(0);
		const auto* kind = call.argument<Integer>(1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		return Boolean{call.card_state_resolver.get().origin_is_kind(*card, value)};
	}

	auto is_card_subtype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_CARD_SUBTYPE);

		const auto* card = call.argument<Card>(0);
		const auto* subtype = call.argument<Integer>(1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		const auto result = call.card_state_resolver.get().effective_contains_subtype(*card, value);
		return Boolean{result};
	}

	auto origin_is_card_subtype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_CARD_SUBTYPE);

		const auto* card = call.argument<Card>(0);
		const auto* subtype = call.argument<Integer>(1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		return Boolean{call.card_state_resolver.get().origin_contains_subtype(*card, value)};
	}

	auto is_attribute(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_ATTRIBUTE);

		const auto* card = call.argument<Card>(0);
		const auto* attribute = call.argument<Integer>(1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().effective_contains_kind(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		const auto result = call.card_state_resolver.get().effective_monster_contains_attribute(*card, value);
		return Boolean{result};
	}

	auto origin_is_attribute(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_ATTRIBUTE);

		const auto* card = call.argument<Card>(0);
		const auto* attribute = call.argument<Integer>(1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_monster_kind(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		const auto result = call.card_state_resolver.get().origin_monster_attribute(*card);
		return Boolean{result == value};
	}

	auto is_race(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_RACE);

		const auto* card = call.argument<Card>(0);
		const auto* race = call.argument<Integer>(1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().effective_contains_kind(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		const auto result = call.card_state_resolver.get().effective_monster_race(*card);
		return Boolean{result.contains(value)};
	}

	auto origin_is_race(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_RACE);

		const auto* card = call.argument<Card>(0);
		const auto* race = call.argument<Integer>(1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_monster_kind(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		const auto result = call.card_state_resolver.get().origin_monster_race(*card);
		return Boolean{result == value};
	}

	auto is_archetype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_ARCHETYPE);

		const auto* card = call.argument<Card>(0);
		const auto* archetype = call.argument<Integer>(1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{call.card_state_resolver.get().effective_contains_archetype(*card, id)};
	}

	auto origin_is_archetype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_ARCHETYPE);

		const auto* card = call.argument<Card>(0);
		const auto* archetype = call.argument<Integer>(1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{call.card_state_resolver.get().origin_contains_archetype(*card, id)};
	}

	auto has_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::HAS_LEVEL);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		// 数值修饰不产生原本不存在的属性,适用条件中查询存在性时不递归求修饰
		return Boolean{call.card_state_resolver.get().origin_monster_level(*card).has_value()};
	}

	auto origin_has_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_HAS_LEVEL);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		return Boolean{call.card_state_resolver.get().origin_monster_level(*card).has_value()};
	}

	auto is_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_LEVEL);

		const auto* card = call.argument<Card>(0);
		const auto* level = call.argument<Integer>(1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().effective_contains_kind(*card, domain::CardType::MONSTER))
		{
			return Boolean{false};
		}

		const auto value = level->value();
		const auto result = call.card_state_resolver.get().effective_monster_level(*card);
		return Boolean{result == value};
	}

	auto origin_is_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_IS_LEVEL);

		const auto* card = call.argument<Card>(0);
		const auto* level = call.argument<Integer>(1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_monster_kind(*card))
		{
			return Boolean{false};
		}

		const auto value = level->value();
		const auto result = call.card_state_resolver.get().origin_monster_level(*card);
		return Boolean{result == value};
	}

	auto has_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::HAS_DEFENSE);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		// 数值修饰不产生原本不存在的属性,适用条件中查询存在性时不递归求修饰
		const auto* monster = call.card_state_resolver.get().origin_monster_kind(*card);
		return Boolean{monster && monster->defense()};
	}

	auto origin_has_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_HAS_DEFENSE);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		const auto* monster = call.card_state_resolver.get().origin_monster_kind(*card);
		return Boolean{monster && monster->defense()};
	}

	auto can_change_to_face_down(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CAN_CHANGE_TO_FACE_DOWN);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		const auto placement = static_cast<const state::CardInstance&>(*card).placement();
		const auto* monster = std::get_if<domain::MonsterPlacement>(&placement);
		const auto* extra_monster = std::get_if<domain::ExtraMonsterPlacement>(&placement);
		if (monster == nullptr && extra_monster == nullptr)
		{
			return Value{Boolean{false}};
		}

		const auto position = monster != nullptr ? monster->position : extra_monster->position;
		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return Value{Boolean{false}};
		}

		if (
			card->instance().is_token() ||
			call.card_state_resolver.get().effective_contains_subtype(*card, domain::CardSubtype::LINK))
		{
			return Value{Boolean{false}};
		}

		return Value{Boolean{true}};
	}

	auto is_in_zone(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_IN_ZONE);

		const auto* card = call.argument<Card>(0);
		const auto* zones = call.argument<EnumMask>(1);
		if (card == nullptr || zones == nullptr)
		{
			return std::nullopt;
		}

		const auto zones_mask = zones->to<domain::Zone>();
		const auto zone = state::zone_of(*card);

		return Boolean{zones_mask.contains(zone)};
	}

	auto is_face_up(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_FACE_UP);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		const auto placement = static_cast<const state::CardInstance&>(*card).placement();

		if (const auto position = domain::position_of(placement);
			position.has_value())
		{
			return Boolean{*position == domain::Position::FACE_UP_ATTACK || *position == domain::Position::FACE_UP_DEFENSE};
		}

		// 墓地是表侧表示
		return Boolean{std::holds_alternative<domain::GraveyardPlacement>(placement)};
	}

	auto sent_to_graveyard_this_turn(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SENT_TO_GRAVEYARD_THIS_TURN);

		const state::Query query{call.state};

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (state::zone_of(*card) != domain::Zone::GRAVEYARD)
		{
			return Boolean{false};
		}

		return Boolean{static_cast<const state::CardInstance&>(*card).move_provenance().turn_id == query.turn_id()};
	}

	auto summoned_from_hand(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SUMMONED_FROM_HAND);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Boolean{domain::zone_of(static_cast<const state::CardInstance&>(*card).summon_record().from) == domain::Zone::HAND};
	}

	auto summon_material_count(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SUMMON_MATERIAL_COUNT);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		return Integer{static_cast<Integer::value_type>(card->instance().summon_record().materials.size())};
	}

	auto is_printed_unknown(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::IS_PRINTED_UNKNOWN);

		const auto* card = call.argument<Card>(0);
		const auto* property = call.argument<Integer>(1);
		if (!card || !property)
		{
			return std::nullopt;
		}

		const auto* monster = call.card_state_resolver.get().printed_monster_kind(*card);
		if (!monster)
		{
			return Boolean{false};
		}

		const auto* defense = monster->defense();
		switch (static_cast<domain::NumericProperty>(property->value()))
		{
			case domain::NumericProperty::ATTACK:
			{
				return Boolean{std::holds_alternative<dsl::CardIdentity::Unknown>(monster->attack)};
			}
			case domain::NumericProperty::DEFENSE:
			{
				return Boolean{defense && std::holds_alternative<dsl::CardIdentity::Unknown>(*defense)};
			}
			case domain::NumericProperty::LEVEL:
			case domain::NumericProperty::SCALE_LEFT:
			case domain::NumericProperty::SCALE_RIGHT:
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				return Boolean{false};
			}
		}
	}

	namespace
	{
		// 数值查询只把已确定的数值送入表达式,存在性和印刷问号单独判断
		template<typename Resolver>
			requires std::is_invocable_v<Resolver, const CardStateResolver&, const state::CardInstance&>
		auto read_number(const Call& call, const Resolver resolve) noexcept -> std::optional<Value>
		{
			const auto* card = call.argument<Card>(0);
			if (!card)
			{
				return std::nullopt;
			}

			const auto& resolver = call.card_state_resolver.get();

			if (const auto current = call.primitive == dsl::Primitive::LEVEL || call.primitive == dsl::Primitive::ATTACK || call.primitive == dsl::Primitive::DEFENSE;
				current &&
				!resolver.effective_contains_kind(*card, domain::CardType::MONSTER)
			)
			{
				return std::nullopt;
			}

			if (const auto number = (resolver.*resolve)(card->instance());
				number.has_value())
			{
				return Integer{*number};
			}

			return std::nullopt;
		}
	}

	auto level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::LEVEL);

		return read_number(call, &CardStateResolver::effective_monster_level);
	}

	auto origin_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_LEVEL);

		return read_number(call, &CardStateResolver::origin_monster_level);
	}

	auto overlay_count(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::OVERLAY_COUNT);

		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		return Integer{static_cast<Integer::value_type>(card->instance().overlays().size())};
	}

	auto printed_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PRINTED_LEVEL);

		return read_number(call, &CardStateResolver::printed_monster_level);
	}

	auto printed_rank(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PRINTED_RANK);

		return read_number(call, &CardStateResolver::printed_monster_rank);
	}

	auto attack(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ATTACK);

		return read_number(call, &CardStateResolver::effective_monster_attack);
	}

	auto origin_attack(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_ATTACK);

		return read_number(call, &CardStateResolver::origin_monster_attack);
	}

	auto printed_attack(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PRINTED_ATTACK);

		return read_number(call, &CardStateResolver::printed_monster_attack);
	}

	auto defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::DEFENSE);

		return read_number(call, &CardStateResolver::effective_monster_defense);
	}

	auto origin_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ORIGIN_DEFENSE);

		return read_number(call, &CardStateResolver::origin_monster_defense);
	}

	auto printed_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PRINTED_DEFENSE);

		return read_number(call, &CardStateResolver::printed_monster_defense);
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto this_card([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::THIS_CARD);

		return Card{context.source};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto candidate_card([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CANDIDATE_CARD);

		if (context.frame.element_scopes.empty())
		{
			return std::nullopt;
		}

		return Card{context.frame.element_scopes.back()};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_card([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EVENT_CARD);

		if (!context.event.has_value())
		{
			return std::nullopt;
		}

		const auto* card = context.event->payload.sole_card();
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Card{*card};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_cards([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EVENT_CARDS);

		if (!context.event.has_value())
		{
			return std::nullopt;
		}

		const auto& cards = context.event->payload.cards;
		if (cards.empty())
		{
			return std::nullopt;
		}

		return Group{cards};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_amount([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EVENT_AMOUNT);

		if (!context.event.has_value() || !context.event->payload.amount.has_value())
		{
			return std::nullopt;
		}

		return Integer{*context.event->payload.amount};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_player([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EVENT_PLAYER);

		if (!context.event.has_value() || !context.event->payload.player.has_value())
		{
			return std::nullopt;
		}

		const auto relative = *context.event->payload.player == context.controller ? 0 : 1;
		return Integer{relative};
	}

	auto group_size(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::GROUP_SIZE);

		const auto* group = call.argument<Group>(0);
		if (group == nullptr)
		{
			return std::nullopt;
		}

		return Integer{static_cast<Integer::value_type>(group->size())};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto sole_card(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SOLE_CARD);

		const auto* group = call.argument<Group>(0);
		if (group == nullptr || group->size() != 1)
		{
			return std::nullopt;
		}

		if (const auto* selection = std::get_if<DeckSelection>(context.frame.find(call.expressions.get().front())))
		{
			return selection->cards().front();
		}

		return Card{*group->begin()};
	}

	auto equipped_card([[maybe_unused]] const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EQUIPPED_CARD);

		LIBASSERT_DEBUG_ASSERT(false, "primitive `equipped_card` is not implemented");

		return std::nullopt;
	}
}
