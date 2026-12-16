#pragma once

#include <optional>
#include <vector>

#include <cg/domain/event.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/card.hpp>

#include <cg/state/slot.hpp>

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
		// 发动时的支付先于所有链环的结算
		// 结算中已经过后续处理的事件仍可触发必发和选发「场合」
		enum class Stage : std::uint8_t
		{
			ACTIVATION,
			EARLIER,
			CURRENT,
		};

		domain::EventCode code;
		Stage stage;
		// 与前一条记录同批,例如一次破坏产生的破坏和送墓事件
		bool same_batch;

		EventPayload payload;

	private:
		PendingEvent(const domain::EventCode code, EventPayload payload) noexcept
			: code{code},
			  stage{Stage::CURRENT},
			  same_batch{false},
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

		// first是调用原语前的事件数
		// 保留首条的批次边界,将同一动作的其余记录并入这一批
		auto group_from(const size_type first) noexcept -> void
		{
			for (auto index = first + 1; index < size(); ++index)
			{
				this->operator[](index).same_batch = true;
			}
		}

		// 后段已执行完毕,只从它开始前的位置向前回溯,保留后段新产生的事件
		// 遇到已过时点的记录或发动代价就停止,这些记录仍要参与链后的诱发收集
		auto break_effect(const size_type before) noexcept -> void
		{
			for (auto index = before; index != 0 && this->operator[](index - 1).stage == PendingEvent::Stage::CURRENT; --index)
			{
				this->operator[](index - 1).stage = PendingEvent::Stage::EARLIER;
			}
		}
	};

	// - 同一时点可能同时有多个事件(如一次效果同时破坏两张卡)
	class EventWindow
	{
	public:
		// FIXME(OPT): 定义在一个合适的地方
		using size_type = std::uint16_t;
		constexpr static size_type max_chain_link = std::numeric_limits<size_type>::max();

		dsl::TriggerSource source;
		// 产生本事件的链环(从1开始,0表示未关联链环)
		size_type chain_link;
		// 与前一条记录同批,例如一次破坏产生的破坏和送墓事件
		bool same_batch;
		// 该事件是否仍属于最后处理,与它是否是列表末项无关
		bool current;

		EventPayload payload;

	private:
		EventWindow(const dsl::TriggerSource source, EventPayload payload) noexcept
			: source{source},
			  chain_link{0},
			  same_batch{false},
			  current{true},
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

		// 先保留本环内的时点判断,收集整条连锁时再检查后续是否还有其他环经过处理
		explicit(false) EventWindow(PendingEvent event, const size_type link = 0) noexcept
			: source{event.code},
			  chain_link{link},
			  same_batch{event.same_batch},
			  current{event.stage == PendingEvent::Stage::CURRENT},
			  payload{std::move(event.payload)} {}
	};

	class EventWindowList : public std::vector<EventWindow>
	{
	public:
		using vector::vector;

		// 流程层的一次处理也可能产生多条记录,如手牌调整时同时丢弃多张卡
		auto group_from(const size_type first) noexcept -> void
		{
			for (auto index = first + 1; index < size(); ++index)
			{
				this->operator[](index).same_batch = true;
			}
		}

		// 流程层在追加新窗口前调用,例如召唤宣言前先结束祭品解放的即时响应时点
		auto break_effect() noexcept -> void
		{
			for (auto& window: *this)
			{
				window.current = false;
			}
		}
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

	// FIXME: 放到一个合适的地方
	[[nodiscard]] constexpr auto is_end_phase_window(const EventWindow& window) noexcept -> bool
	{
		constexpr auto end = dsl::TriggerSource{dsl::PeriodRef{domain::Phase::END}};

		return window.source == end;
	}

	// FIXME: 放到一个合适的地方
	[[nodiscard]] constexpr auto is_end_phase_window(const EventWindowList& windows) noexcept -> bool
	{
		return windows.size() == 1 && is_end_phase_window(windows.front());
	}
}
