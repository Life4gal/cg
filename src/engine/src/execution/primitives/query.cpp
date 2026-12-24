#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/card_state_resolver.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	auto is_code(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* code = call.argument<Integer>(1);
		if (card == nullptr || code == nullptr)
		{
			return std::nullopt;
		}

		const auto expected = static_cast<domain::CardCode>(
			static_cast<std::underlying_type_t<domain::CardCode>>(*code)
		);
		return Boolean{call.card_state_resolver.get().has_code(*card, expected)};
	}

	auto is_card_type(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* kind = call.argument<Integer>(1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		const auto result = call.card_state_resolver.get().contains_card_type(*card, value);
		return Boolean{result};
	}

	auto origin_is_card_type(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* kind = call.argument<Integer>(1);
		if (card == nullptr || kind == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardType>(static_cast<std::underlying_type_t<domain::CardType>>(*kind));
		return Boolean{call.card_state_resolver.get().origin_is_card_type(*card, value)};
	}

	auto is_card_subtype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* subtype = call.argument<Integer>(1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		const auto result = call.card_state_resolver.get().contains_card_subtype(*card, value);
		return Boolean{result};
	}

	auto origin_is_card_subtype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* subtype = call.argument<Integer>(1);
		if (card == nullptr || subtype == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::CardSubtype>(static_cast<std::underlying_type_t<domain::CardSubtype>>(*subtype));
		return Boolean{call.card_state_resolver.get().origin_is_card_subtype(*card, value)};
	}

	auto is_attribute(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* attribute = call.argument<Integer>(1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		const auto result = call.card_state_resolver.get().contains_attribute(*card, value);
		return Boolean{result};
	}

	auto origin_is_attribute(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* attribute = call.argument<Integer>(1);
		if (card == nullptr || attribute == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Attribute>(static_cast<std::underlying_type_t<domain::Attribute>>(*attribute));
		return Boolean{call.card_state_resolver.get().origin_is_attribute(*card, value)};
	}

	auto is_race(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* race = call.argument<Integer>(1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		const auto result = call.card_state_resolver.get().contains_race(*card, value);
		return Boolean{result};
	}

	auto origin_is_race(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* race = call.argument<Integer>(1);
		if (card == nullptr || race == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Race>(static_cast<std::underlying_type_t<domain::Race>>(*race));
		return Boolean{call.card_state_resolver.get().origin_is_race(*card, value)};
	}

	auto is_archetype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* archetype = call.argument<Integer>(1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{call.card_state_resolver.get().has_archetype(*card, id)};
	}

	auto origin_is_archetype(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* archetype = call.argument<Integer>(1);
		if (card == nullptr || archetype == nullptr)
		{
			return std::nullopt;
		}

		const dsl::ArchetypeId id{static_cast<dsl::ArchetypeId::value_type>(static_cast<Integer::value_type>(*archetype))};
		return Boolean{call.card_state_resolver.get().origin_has_archetype(*card, id)};
	}

	auto has_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		// 数值修饰不产生原本不存在的属性,适用条件中查询存在性时不递归求修饰
		return Boolean{call.card_state_resolver.get().origin_level(*card).has_value()};
	}

	auto origin_has_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		return Boolean{call.card_state_resolver.get().origin_level(*card).has_value()};
	}

	auto is_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* level = call.argument<Integer>(1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return Boolean{false};
		}

		const auto value = static_cast<std::underlying_type_t<domain::LevelRank>>(*level);
		return Boolean{value && call.card_state_resolver.get().level(*card) == value};
	}

	auto origin_is_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* level = call.argument<Integer>(1);
		if (card == nullptr || level == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_is_monster_card(*card))
		{
			return Boolean{false};
		}

		const auto value = static_cast<std::underlying_type_t<domain::LevelRank>>(*level);
		return Boolean{call.card_state_resolver.get().origin_is_level(*card, value)};
	}

	auto has_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		// 数值修饰不产生原本不存在的属性,适用条件中查询存在性时不递归求修饰
		return Boolean{call.card_state_resolver.get().origin_defense(*card).has_value()};
	}

	auto origin_has_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (!card)
		{
			return std::nullopt;
		}

		return Boolean{call.card_state_resolver.get().origin_defense(*card).has_value()};
	}

	auto can_change_to_face_down(const Call& call, Context&) noexcept -> std::optional<Value>
	{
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

		if (static_cast<const state::CardInstance&>(*card).is_token() || call.card_state_resolver.get().contains_card_subtype(*card, domain::CardSubtype::LINK))
		{
			return Value{Boolean{false}};
		}

		return Value{Boolean{true}};
	}

	auto is_in_zone(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		const auto* zones = call.argument<EnumMask>(1);
		if (card == nullptr || zones == nullptr)
		{
			return std::nullopt;
		}

		const auto zones_mask = to_enum_mask<domain::Zone>(*zones);
		const auto zone = state::zone_of(*card);

		return Boolean{zones_mask.contains(zone)};
	}

	auto is_face_up(const Call& call, Context&) noexcept -> std::optional<Value>
	{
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
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Boolean{domain::zone_of(static_cast<const state::CardInstance&>(*card).summon_record().from) == domain::Zone::HAND};
	}

	auto level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		if (const auto value = call.card_state_resolver.get().level(*card))
		{
			return Integer{*value};
		}

		return std::nullopt;
	}

	auto origin_level(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().origin_is_monster_card(*card))
		{
			return std::nullopt;
		}

		if (const auto value = call.card_state_resolver.get().origin_level(*card))
		{
			return Integer{*value};
		}

		return std::nullopt;
	}

	auto attack(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		// 原本值 + 静态修饰(原本值见origin_attack)
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{call.card_state_resolver.get().attack(*card)};
	}

	auto origin_attack(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		return Integer{call.card_state_resolver.get().origin_attack(*card)};
	}

	auto defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		// 原本值 + 静态修饰(原本值见origin_defense)
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		if (const auto value = call.card_state_resolver.get().defense(*card))
		{
			return Integer{*value};
		}

		return std::nullopt;
	}

	auto origin_defense(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (!call.card_state_resolver.get().contains_card_type(*card, domain::CardType::MONSTER))
		{
			return std::nullopt;
		}

		if (const auto value = call.card_state_resolver.get().origin_defense(*card))
		{
			return Integer{*value};
		}

		return std::nullopt;
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto this_card(const Call&, Context& context) noexcept -> std::optional<Value>
	{
		return Card{context.source};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto candidate_card(const Call&, Context& context) noexcept -> std::optional<Value>
	{
		if (context.frame.element_scopes.empty())
		{
			return std::nullopt;
		}

		return Card{context.frame.element_scopes.back()};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_card(const Call&, Context& context) noexcept -> std::optional<Value>
	{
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
	auto event_cards(const Call&, Context& context) noexcept -> std::optional<Value>
	{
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
	auto event_amount(const Call&, Context& context) noexcept -> std::optional<Value>
	{
		if (!context.event.has_value() || !context.event->payload.amount.has_value())
		{
			return std::nullopt;
		}

		return Integer{*context.event->payload.amount};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto event_player(const Call&, Context& context) noexcept -> std::optional<Value>
	{
		if (!context.event.has_value() || !context.event->payload.player.has_value())
		{
			return std::nullopt;
		}

		const auto relative = *context.event->payload.player == context.controller ? 0 : 1;
		return Integer{relative};
	}

	auto group_size(const Call& call, Context&) noexcept -> std::optional<Value>
	{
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

	auto equipped_card(const Call&, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(false, "primitive `equipped_card` is not implemented");

		return std::nullopt;
	}
}
