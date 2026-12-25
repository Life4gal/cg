#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/content/card_set.hpp>
#include <cg/content/state_registry.hpp>
#include <cg/execution/context.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto has_state(const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::HAS_STATE);

		const auto* card = call.argument<Card>(0);
		const auto* key = call.argument<Integer>(1);
		if (card == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{call.state};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.has_state(*card, state_key)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto card_state(const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::STATE);

		const auto* card = call.argument<Card>(0);
		const auto* key = call.argument<Integer>(1);
		if (card == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{call.state};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Integer{query.state(*card, state_key)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto state_card(const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::STATE_CARD);

		const auto* card = call.argument<Card>(0);
		const auto* key = call.argument<Integer>(1);
		const auto* target = call.argument<Card>(2);
		if (card == nullptr || key == nullptr || target == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{call.state};
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.state_card(*card, state_key, *target)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto has_player_state(const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::HAS_PLAYER_STATE);

		const auto* player = call.argument<Integer>(0);
		const auto* key = call.argument<Integer>(1);
		if (player == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{call.state};
		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Boolean{query.has_player_state(state_player, state_key)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto player_state(const Call& call, [[maybe_unused]] Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PLAYER_STATE);

		const auto* player = call.argument<Integer>(0);
		const auto* key = call.argument<Integer>(1);
		if (player == nullptr || key == nullptr)
		{
			return std::nullopt;
		}

		const state::Query query{call.state};
		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};

		return Integer{query.player_state(state_player, state_key)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto set_state(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SET_STATE);

		state::Modify modify{call.state};

		const auto* card = call.argument<Card>(0);
		const auto* key = call.argument<Integer>(1);
		const auto* value = call.argument<Integer>(2);
		if (card == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = call.card_set.get().states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::CARD)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_state(modify.acquire(*card), state_key, declaration->lifetime, *value);

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto set_state_card(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SET_STATE_CARD);

		state::Modify modify{call.state};

		const auto* card = call.argument<Card>(0);
		const auto* key = call.argument<Integer>(1);
		const auto* value = call.argument<Card>(2);
		if (card == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = call.card_set.get().states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::CARD)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_state(modify.acquire(*card), state_key, declaration->lifetime, *value);

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto set_player_state(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SET_PLAYER_STATE);

		state::Modify modify{call.state};

		const auto* player = call.argument<Integer>(0);
		const auto* key = call.argument<Integer>(1);
		const auto* value = call.argument<Integer>(2);
		if (player == nullptr || key == nullptr || value == nullptr)
		{
			return std::nullopt;
		}

		const auto state_player = static_cast<domain::Player>(static_cast<std::underlying_type_t<domain::Player>>(*player));
		const auto state_key = dsl::StateKey{static_cast<dsl::StateKey::value_type>(*key)};
		const auto* declaration = call.card_set.get().states().declaration_of(state_key);
		if (declaration == nullptr || declaration->scope != dsl::StateScope::PLAYER)
		{
			// 声明的作用域必须和原语一致(卡级键不能写玩家表,反之亦然)
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.set_player_state(state_player, state_key, declaration->lifetime, static_cast<std::int32_t>(*value));

		return Void{};
	}

	namespace
	{
		auto grant_property(const Call& call, const Context& context, const dsl::Primitive modifier) noexcept -> std::optional<Value>
		{
			if (call.arguments.size() != 4)
			{
				return std::nullopt;
			}

			const auto* cards = call.argument<Group>(0);
			const auto* property = call.argument<Integer>(1);
			const auto* amount = call.argument<Integer>(2);
			const auto* lifetime = call.argument<Integer>(3);
			if (cards == nullptr || property == nullptr || amount == nullptr || lifetime == nullptr)
			{
				return std::nullopt;
			}

			if (context.mode == InvokeMode::DRY_RUN)
			{
				return Void{};
			}

			state::Modify modify{call.state};

			for (const auto card: *cards)
			{
				const auto property_value = static_cast<state::LingeringModifier::value_type>(*property);
				const auto amount_value = static_cast<state::LingeringModifier::value_type>(*amount);
				const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

				modify.add_lingering_modifier(
					{
							.source = context.source,
							.target = card,
							.primitive = modifier,
							.lifetime = lifetime_value,
							.args = {property_value, amount_value},
					}
				);
			}

			return Void{};
		}
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto grant_base_numeric_property(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::GRANT_BASE_NUMERIC_PROPERTY);

		return grant_property(call, context, dsl::Primitive::SET_BASE_NUMERIC_PROPERTY);
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto grant_numeric_property(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::GRANT_NUMERIC_PROPERTY);

		return grant_property(call, context, dsl::Primitive::ADD_NUMERIC_PROPERTY);
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto negate_effects(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_EFFECTS);

		state::Modify modify{call.state};

		if (call.arguments.size() != 2)
		{
			return std::nullopt;
		}

		const auto* cards = call.argument<Group>(0);
		const auto* lifetime = call.argument<Integer>(1);
		if (cards == nullptr || lifetime == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

			modify.add_lingering_modifier(
				{
						.source = context.source,
						.target = card,
						.primitive = dsl::Primitive::NEGATE_EFFECTS,
						.lifetime = lifetime_value,
						.args = {},
				}
			);
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto cannot_activate_effects(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CANNOT_ACTIVATE_EFFECTS);

		state::Modify modify{call.state};

		if (call.arguments.size() != 2)
		{
			return std::nullopt;
		}

		const auto* cards = call.argument<Group>(0);
		const auto* lifetime = call.argument<Integer>(1);
		if (cards == nullptr || lifetime == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto card: *cards)
		{
			const auto lifetime_value = static_cast<dsl::StateLifetime>(static_cast<std::underlying_type_t<dsl::StateLifetime>>(*lifetime));

			modify.add_lingering_modifier(
				{
						.source = context.source,
						.target = card,
						.primitive = dsl::Primitive::CANNOT_ACTIVATE_EFFECTS,
						.lifetime = lifetime_value,
						.args = {},
				}
			);
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto prevent_attack_this_turn(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PREVENT_ATTACK_THIS_TURN);

		state::Modify modify{call.state};

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		if (const auto zone = state::zone_of(*card);
			zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER)
		{
			return std::nullopt;
		}

		if (static_cast<const state::CardInstance&>(*card).has_attacked())
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.prevent_attack(modify.acquire(*card));

		return Void{};
	}
}
