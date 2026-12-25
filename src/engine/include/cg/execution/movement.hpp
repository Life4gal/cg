#pragma once

#include <cg/utility/enum.hpp>

#include <cg/domain/field.hpp>
#include <cg/domain/reason.hpp>

#include <cg/state/slot.hpp>

namespace cg::state
{
	class State;
}

namespace cg::execution
{
	// 只执行已获准的移动并追加事件,合法性、抗性和多张卡的批次边界由调用方决定
	// 效果处理中写入 PendingEventList,流程直接产生的事件写入 EventWindowList
	template<typename Events>
	class Movement
	{
	public:
		using events_type = Events;
		using reasons_type = utility::EnumMask<domain::Reason>;

	private:
		std::reference_wrapper<state::State> state_;
		std::reference_wrapper<events_type> events_;

	public:
		Movement(state::State& state, events_type& events) noexcept;

		auto send_to_graveyard(state::reference_slot_type card, reasons_type reasons) noexcept -> void;
		auto discard(state::reference_slot_type card, domain::Reason reason) noexcept -> void;
		auto release(state::reference_slot_type card, reasons_type reasons = {}) noexcept -> void;
		auto destroy(state::reference_slot_type card, reasons_type reasons) noexcept -> void;
		auto battle_destroy(state::reference_slot_type card) noexcept -> void;

		// 回收和除外
		auto return_to_hand(state::reference_slot_type card, domain::Reason reason) noexcept -> void;
		auto return_to_extra_deck(state::reference_slot_type card, domain::Reason reason) noexcept -> void;

		// 只有实际回到卡组才需要将持有者计入后续洗牌
		[[nodiscard]] auto return_to_deck(state::reference_slot_type card, domain::Reason reason, domain::ReturnDeckPlacement placement) noexcept -> bool;
		auto banish(state::reference_slot_type card, domain::Reason reason, domain::Position position) noexcept -> void;

		[[nodiscard]] auto detach_overlay(state::reference_slot_type host, state::reference_slot_type material) noexcept -> bool;
	};
}
