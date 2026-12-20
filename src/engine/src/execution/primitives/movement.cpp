#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/card_state_resolver.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		[[nodiscard]] auto move_reason(const Context& context) noexcept -> domain::Reason
		{
			return context.mode == InvokeMode::PAY_COST ? domain::Reason::COST : domain::Reason::EFFECT;
		}
	}

	auto discard(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		state::Modify modify{call.state};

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

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context), domain::Reason::DISCARD});

			context.pending_events.emplace_back(domain::EventCode::DISCARDED, card);
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto reveal(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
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
		state::Modify modify{call.state};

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

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context)});

			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	auto return_to_deck(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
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
		for (const auto card: *cards)
		{
			const auto owner = card.get().owner();
			if (top)
			{
				modify.move_to_deck_top(modify.acquire(card), {move_reason(context)});
			}
			else
			{
				modify.move_to_deck(modify.acquire(card), {move_reason(context)});
			}

			context.pending_events.emplace_back(domain::EventCode::RETURNED_TO_DECK, card);

			if (!std::ranges::contains(owners, owner))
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
		state::Modify modify{call.state};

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

		for (const auto card: *cards)
		{
			modify.move_to_graveyard(modify.acquire(card), {move_reason(context), domain::Reason::RELEASE});

			context.pending_events.emplace_back(domain::EventCode::RELEASED, card);
			context.pending_events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return Void{};
	}

	auto draw(const Call& call, Context& context, StatementResult& result) noexcept -> std::optional<Value>
	{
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
		state::Modify modify{call.state};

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

		for (const auto card: *cards)
		{
			// 额外卡组怪兽可以成为回收对象,实际回额外卡组,不产生加入手牌事件
			if (call.card_state_resolver.get().origin_is_card_subtypes(card, extra_deck_subtypes))
			{
				modify.move_to_extra_deck(modify.acquire(card), {domain::Reason::EFFECT});

				context.pending_events.emplace_back(domain::EventCode::SENT_TO_EXTRA_DECK, card);
				continue;
			}

			modify.move_to_hand(modify.acquire(card), {domain::Reason::EFFECT}, domain::Position::FACE_DOWN_DEFENSE);

			context.pending_events.emplace_back(domain::EventCode::RETURNED_TO_HAND, card);
		}

		return Void{};
	}

	auto banish(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		state::Modify modify{call.state};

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

		for (const auto card: *cards)
		{
			modify.move_to_banished(modify.acquire(card), {move_reason(context)}, position);

			context.pending_events.emplace_back(domain::EventCode::BANISHED, card);
		}

		return Void{};
	}

	auto change_position(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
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
