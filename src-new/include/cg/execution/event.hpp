#pragma once

#include <optional>
#include <vector>

#include <cg/domain/event.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/card.hpp>

#include <cg/dsl/trigger.hpp>

#include <cg/state/slot.hpp>

namespace cg::execution
{
	// 事件载荷:两个事件类型共有、且"可能没有"的附加信息
	class EventPayload
	{
	public:
		using value_type = std::underlying_type_t<domain::AttackDefense>;

		// 事件关联玩家(如"受到伤害的玩家")
		std::optional<domain::Player> player;
		// 事件数值(如伤害/回复量)
		std::optional<value_type> amount;
	};

	// 结算过程中产生的事件,由流程层在连锁结算后统一开时点
	class PendingEvent
	{
	public:
		domain::EventCode code;
		state::reference_slot_type card;

		EventPayload payload;

		// 最常用的形态:只有事件码 + 主体卡
		PendingEvent(const domain::EventCode code, const state::reference_slot_type card) noexcept
			: code{code},
			  card{card} {}

		// 带载荷的形态(如效果伤害/回复)
		PendingEvent(const domain::EventCode code, const state::reference_slot_type card, const EventPayload payload) noexcept
			: code{code},
			  card{card},
			  payload{payload} {}

		PendingEvent(
			const domain::EventCode code,
			const state::reference_slot_type card,
			const domain::Player player
		) noexcept
			: PendingEvent{code, card, EventPayload{.player = player, .amount = std::nullopt}} {}

		PendingEvent(
			const domain::EventCode code,
			const state::reference_slot_type card,
			const domain::Player player,
			const EventPayload::value_type value
		) noexcept
			: PendingEvent{code, card, EventPayload{.player = player, .amount = value}} {}
	};

	class PendingEventList : public std::vector<PendingEvent>
	{
	public:
		using vector::vector;
	};

	// 事件快照:source是触发身份(事件码/期间),card/payload是随触发链保留的附加信息
	// - 期间事件(准备阶段开始、伤害步骤…)没有关联卡,所以card是可选
	// - 同一时点可能同时有多个事件(如一次效果同时破坏两张卡)
	class EventWindow
	{
	public:
		dsl::TriggerSource source;
		std::optional<state::reference_slot_type> card;

		EventPayload payload;

		explicit EventWindow(const dsl::TriggerSource source) noexcept
			: source{source},
			  card{std::nullopt} {}

		EventWindow(
			const dsl::TriggerSource source,
			const std::optional<state::reference_slot_type> card
		) noexcept
			: source{source},
			  card{card} {}

		EventWindow(
			const dsl::TriggerSource source,
			const std::optional<state::reference_slot_type> card,
			const EventPayload payload
		) noexcept
			: source{source},
			  card{card},
			  payload{payload} {}

		EventWindow(
			const dsl::TriggerSource source,
			const std::optional<state::reference_slot_type> card,
			const domain::Player player
		) noexcept
			: EventWindow{source, card, EventPayload{.player = player, .amount = std::nullopt}} {}

		EventWindow(
			const dsl::TriggerSource source,
			const std::optional<state::reference_slot_type> card,
			const domain::Player player,
			const EventPayload::value_type value
		) noexcept
			: EventWindow{source, card, EventPayload{.player = player, .amount = value}} {}

		// `ranges::to`需要支持PendingEvent可以隐式转换为EventWindow,所以必须`explicit(false)`
		explicit(false) EventWindow(const PendingEvent& event) noexcept
			: EventWindow{event.code, event.card, event.payload} {}
	};

	class EventWindowList : public std::vector<EventWindow>
	{
	public:
		using vector::vector;
	};
}
