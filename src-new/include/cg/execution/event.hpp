#pragma once

#include <optional>
#include <vector>

#include <cg/domain/event.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/card.hpp>

#include <cg/dsl/trigger.hpp>

namespace cg::execution
{
	// 事件载荷:两个事件类型共有、且"可能没有"的附加信息
	class EventPayload
	{
	public:
		using value_type = std::underlying_type_t<domain::AttackDefense>;

		// 事件关联的卡牌(可能有多个)
		state::reference_slots_type cards;
		// 事件关联玩家(如"受到伤害的玩家")
		std::optional<domain::Player> player;
		// 事件数值(如伤害/回复量)
		std::optional<value_type> amount;

		[[nodiscard]] auto sole_card() const noexcept -> state::optional_slot_type
		{
			if (cards.size() != 1)
			{
				return nullptr;
			}

			return &cards.front().get();
		}
	};

	// 结算过程中产生的事件,由流程层在连锁结算后统一开时点
	class PendingEvent
	{
	public:
		domain::EventCode code;
		EventPayload payload;

	private:
		PendingEvent(const domain::EventCode code, EventPayload payload) noexcept
			: code{code},
			  payload{std::move(payload)} {}

	public:
		explicit PendingEvent(const domain::EventCode code) noexcept
			: PendingEvent{code, EventPayload{}} {}

		PendingEvent(
			const domain::EventCode code,
			const state::reference_slot_type card,
			const std::optional<domain::Player> player = std::nullopt,
			const std::optional<EventPayload::value_type> amount = std::nullopt
		) noexcept
			: PendingEvent{code, {.cards = {card}, .player = player, .amount = amount}} {}

		PendingEvent(
			const domain::EventCode code,
			state::reference_slots_type cards,
			const std::optional<domain::Player> player = std::nullopt,
			const std::optional<EventPayload::value_type> amount = std::nullopt
		) noexcept
			: PendingEvent{code, {.cards = std::move(cards), .player = player, .amount = amount}} {}
	};

	class PendingEventList : public std::vector<PendingEvent>
	{
	public:
		using vector::vector;
	};

	// - 同一时点可能同时有多个事件(如一次效果同时破坏两张卡)
	class EventWindow
	{
	public:
		dsl::TriggerSource source;
		EventPayload payload;

	private:
		EventWindow(const dsl::TriggerSource source, EventPayload payload) noexcept
			: source{source},
			  payload{std::move(payload)} {}

	public:
		explicit EventWindow(const dsl::TriggerSource source) noexcept
			: EventWindow{source, EventPayload{}} {}

		EventWindow(
			const dsl::TriggerSource source,
			const state::reference_slot_type card,
			const std::optional<domain::Player> player = std::nullopt,
			const std::optional<EventPayload::value_type> amount = std::nullopt
		) noexcept
			: EventWindow{source, {.cards = {card}, .player = player, .amount = amount}} {}

		EventWindow(
			const dsl::TriggerSource source,
			state::reference_slots_type cards,
			const std::optional<domain::Player> player = std::nullopt,
			const std::optional<EventPayload::value_type> amount = std::nullopt
		) noexcept
			: EventWindow{source, {.cards = std::move(cards), .player = player, .amount = amount}} {}

		// `ranges::to`需要支持PendingEvent可以隐式转换为EventWindow,所以必须`explicit(false)`
		explicit(false) EventWindow(PendingEvent event) noexcept
			: source{event.code},
			  payload{std::move(event.payload)} {}
	};

	class EventWindowList : public std::vector<EventWindow>
	{
	public:
		using vector::vector;
	};

	// FIXME: 放到一个合适的地方
	[[nodiscard]] constexpr auto summon_negated_event(const EventWindow& event) noexcept -> std::optional<domain::EventCode>
	{
		const auto* code = std::get_if<domain::EventCode>(&event.source);
		if (code == nullptr)
		{
			return std::nullopt;
		}

		if (*code == domain::EventCode::NORMAL_SUMMON_DECLARED)
		{
			return domain::EventCode::NORMAL_SUMMON_NEGATED;
		}

		if (*code == domain::EventCode::FLIP_SUMMON_DECLARED)
		{
			return domain::EventCode::FLIP_SUMMON_NEGATED;
		}

		if (*code == domain::EventCode::SPECIAL_SUMMON_DECLARED)
		{
			return domain::EventCode::SPECIAL_SUMMON_NEGATED;
		}

		return std::nullopt;
	}
}
