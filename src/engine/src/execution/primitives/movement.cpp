#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/movement.hpp>
#include <cg/execution/card_state_resolver.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		[[nodiscard]] auto move_reason(const Context& context) noexcept -> domain::Reason
		{
			return context.mode == InvokeMode::PAY_COST ? domain::Reason::COST : domain::Reason::EFFECT;
		}
	}

	auto detach_overlay(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::DETACH_OVERLAY);

		const auto host = context.source;
		const auto materials = host.get().overlays();

		if (
			!state::is_monster_zone(host) ||
			host.get().controller() != context.controller ||
			materials.empty()
		)
		{
			co_return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			co_return Void{};
		}
		if (context.mode != InvokeMode::PAY_COST)
		{
			co_return std::nullopt;
		}

		const auto selected = co_await call.decisions.get().ask<OverlaySelectionDecision>(
			{
					.player = context.controller,
					.host = host,
					.candidates = materials,
			}
		);

		if (Movement movement{call.state, context.pending_events};
			!selected.has_value() ||
			!movement.detach_overlay(host, *selected)
		)
		{
			co_return std::nullopt;
		}

		co_return Void{};
	}

	auto discard(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::DISCARD);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			movement.discard(card, move_reason(context));
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto reveal(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::REVEAL);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		utility::EnumMask viewers{domain::opponent_of(context.controller)};
		if (const auto* selected_viewers = call.argument<EnumMask>(1);
			selected_viewers != nullptr)
		{
			viewers = {};
			for (const auto player: players_of(context, *selected_viewers))
			{
				viewers.add_with(player);
			}
		}

		if (!cards->empty() && !viewers.empty())
		{
			Disclosure disclosure{.viewers = viewers, .cards = {}};
			disclosure.cards.reserve(cards->size());

			for (const auto card: *cards)
			{
				const auto code = card.get().code();
				if (!code.has_value())
				{
					return std::nullopt;
				}
				disclosure.cards.push_back(*code);
			}

			call.disclosures.get().push_back(std::move(disclosure));
		}
		return Void{};
	}

	auto send_to_graveyard(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SEND_TO_GRAVEYARD);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			movement.send_to_graveyard(card, {move_reason(context)});
		}

		return Void{};
	}

	auto return_to_deck(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::RETURN_TO_DECK);

		state::Modify modify{call.state};

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		auto shuffle = true;
		if (const auto* value = call.argument<Boolean>(1);
			value != nullptr)
		{
			shuffle = static_cast<bool>(*value);
		}

		auto top = false;
		if (const auto* value = call.argument<Boolean>(2);
			value != nullptr)
		{
			top = static_cast<bool>(*value);
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		std::vector<domain::Player> owners{};
		const auto placement = top ? domain::ReturnDeckPlacement::TOP : domain::ReturnDeckPlacement::BOTTOM;
		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			// 返回额外卡组的怪兽不参与主卡组置顶和洗牌
			if (call.card_state_resolver.get().origin_contains_any_subtypes(card, extra_deck_subtypes))
			{
				movement.return_to_extra_deck(card, move_reason(context));
				continue;
			}

			if (const auto owner = card.get().owner();
				movement.return_to_deck(card, move_reason(context), placement) && !std::ranges::contains(owners, owner))
			{
				owners.push_back(owner);
			}
		}

		if (shuffle)
		{
			for (const auto owner: owners)
			{
				modify.shuffle_deck(owner, call.random);
			}
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto shuffle_deck(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SHUFFLE_DECK);

		state::Modify modify{call.state};

		const auto* players = call.argument<EnumMask>(0);
		if (players == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto player: players_of(context, *players))
		{
			modify.shuffle_deck(player, call.random);
		}

		return Void{};
	}

	auto release(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::RELEASE);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			movement.release(card, {move_reason(context)});
		}

		return Void{};
	}

	auto draw(const Call& call, Context& context, StatementResult& result) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::DRAW);

		const auto* players_mask = call.argument<EnumMask>(0);
		const auto* count = call.argument<Integer>(1);
		if (players_mask == nullptr || count == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN || *count <= 0)
		{
			return Integer{0};
		}

		const state::Query query{call.state};
		state::Modify modify{call.state};

		Integer::value_type drawn{};

		for (const auto players = players_of(context, *players_mask);
		     const auto player: players)
		{
			const auto peek_result = query.deck_peek(player, static_cast<state::Query::size_type>(*count));
			// 必须抽的张数超过余量才判负,恰好抽完仍可继续决斗
			// - 先记录败方,即使一张也抽不到,仍要处理同时抽卡的另一方(如变形壶)
			if (peek_result.insufficient())
			{
				result.resolution.losers.add_with(player);
				result.resolution.reason = domain::WinReason::DECK_OUT;
			}

			if (peek_result.cards.empty())
			{
				continue;
			}

			auto cards = modify.draw_available_cards(peek_result);
			drawn += static_cast<Integer::value_type>(cards.size());

			const auto amount = static_cast<EventPayload::value_type>(cards.size());
			context.pending_events.emplace_back(domain::EventCode::CARD_DRAWN, std::move(cards), player, amount);
		}

		return Integer{drawn};
	}

	auto add_to_hand(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::ADD_TO_HAND);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			// 额外卡组怪兽回收时回到额外卡组
			if (call.card_state_resolver.get().origin_contains_any_subtypes(card, extra_deck_subtypes))
			{
				movement.return_to_extra_deck(card, domain::Reason::EFFECT);
			}
			else
			{
				movement.return_to_hand(card, domain::Reason::EFFECT);
			}
		}

		return Void{};
	}

	auto banish(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::BANISH);

		const auto* cards = call.argument<Group>(0);
		const auto* face_down = call.argument<Boolean>(1);
		if (cards == nullptr || face_down == nullptr)
		{
			return std::nullopt;
		}

		const auto position = *face_down ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK;

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (Movement movement{call.state, context.pending_events};
		     const auto card: *cards)
		{
			movement.banish(card, move_reason(context), position);
		}

		return Void{};
	}

	auto change_position(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CHANGE_POSITION);

		state::Modify modify{call.state};

		const auto* card = call.argument<Card>(0);
		const auto* position = call.argument<Integer>(1);
		if (card == nullptr || position == nullptr)
		{
			return std::nullopt;
		}

		if (!state::is_field_zone(*card))
		{
			return std::nullopt;
		}

		const auto value = static_cast<domain::Position>(static_cast<std::underlying_type_t<domain::Position>>(*position));
		// 群体改变表示时跳过不适用者,不能发出虚假的变更或翻转事件
		if (state::is_monster_zone(*card) && !call.card_state_resolver.get().origin_monster_link_marker(*card).empty())
		{
			return Void{};
		}
		if (context.mode == InvokeMode::DRY_RUN || state::is_position_of(*card, value))
		{
			return Void{};
		}

		const auto flipped = modify.change_position(modify.acquire(*card), value);
		context.pending_events.emplace_back(domain::EventCode::POSITION_CHANGED, *card);
		if (flipped)
		{
			// 里侧 → 表侧:翻转时点(效果翻面不是反转召唤)
			context.pending_events.emplace_back(domain::EventCode::FLIP, *card);
		}

		return Void{};
	}
}
