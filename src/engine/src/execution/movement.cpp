#include <cg/execution/movement.hpp>

#include <initializer_list>

#include <cg/state/modify.hpp>
#include <cg/execution/event.hpp>

namespace cg::execution
{
	namespace
	{
		template<typename Events, typename Move>
			requires std::is_invocable_r_v<bool, Move, state::Modify&, state::CardInstance&>
		auto move_card(
			state::State& state,
			Events& events,
			const state::reference_slot_type card,
			const std::initializer_list<domain::EventCode> codes,
			const Move& move
		) noexcept -> bool //
			requires requires
			{
				events.emplace_back(std::declval<domain::EventCode>(), std::declval<state::reference_slot_type>());
			}
		{
			using enum domain::EventCode;

			state::Modify modify{state};

			const auto move_and_record = [&]() noexcept -> bool
			{
				if (!move(modify, modify.acquire(card)))
				{
					return false;
				}

				for (const auto code: codes)
				{
					events.emplace_back(code, card);
				}

				return true;
			};

			const auto& overlays = card.get().overlays();
			if (overlays.empty())
			{
				return move_and_record();
			}

			// 状态层清算时会清空宿主的列表,只在有素材时按原顺序复制实例引用
			const auto materials = overlays;
			if (!move_and_record())
			{
				return false;
			}

			// 素材只按实际去向登记送墓事件,不继承宿主的破坏、解放等原因
			for (const auto material: materials)
			{
				if (state::zone_of(material.get()) == domain::Zone::GRAVEYARD)
				{
					events.emplace_back(SENT_TO_GRAVEYARD, material);
				}
			}

			return true;
		}

		template<typename Events>
		auto to_graveyard(
			state::State& state,
			Events& events,
			const state::reference_slot_type card,
			const utility::EnumMask<domain::Reason> reasons,
			const std::initializer_list<domain::EventCode> codes
		) noexcept -> void //
			requires requires
			{
				events.emplace_back(std::declval<domain::EventCode>(), std::declval<state::reference_slot_type>());
			}
		{
			execution::move_card(
				state,
				events,
				card,
				codes,
				[reasons](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
				{
					return modify.move_to_graveyard(instance, reasons);
				}
			);
		}
	}

	template<typename Events>
	Movement<Events>::Movement(state::State& state, Events& events) noexcept
		: state_{state},
		  events_{events} {}

	template<typename Events>
	auto Movement<Events>::send_to_graveyard(const state::reference_slot_type card, const reasons_type reasons) noexcept -> void
	{
		execution::to_graveyard(
			state_.get(),
			events_.get(),
			card,
			reasons,
			{domain::EventCode::SENT_TO_GRAVEYARD}
		);
	}

	template<typename Events>
	auto Movement<Events>::discard(const state::reference_slot_type card, const domain::Reason reason) noexcept -> void
	{
		execution::to_graveyard(
			state_.get(),
			events_.get(),
			card,
			{reason, domain::Reason::DISCARD},
			{domain::EventCode::DISCARDED, domain::EventCode::SENT_TO_GRAVEYARD}
		);
	}

	template<typename Events>
	auto Movement<Events>::release(const state::reference_slot_type card, const reasons_type reasons) noexcept -> void
	{
		execution::to_graveyard(
			state_.get(),
			events_.get(),
			card,
			reasons.add(domain::Reason::RELEASE),
			{domain::EventCode::RELEASED, domain::EventCode::SENT_TO_GRAVEYARD}
		);
	}

	template<typename Events>
	auto Movement<Events>::destroy(const state::reference_slot_type card, const reasons_type reasons) noexcept -> void
	{
		if (reasons.contains(domain::Reason::BATTLE_DESTROY))
		{
			execution::to_graveyard(
				state_.get(),
				events_.get(),
				card,
				reasons,
				{domain::EventCode::BATTLE_DESTROYED, domain::EventCode::DESTROYED, domain::EventCode::SENT_TO_GRAVEYARD}
			);
		}
		else if (reasons.contains(domain::Reason::DESTROY))
		{
			execution::to_graveyard(
				state_.get(),
				events_.get(),
				card,
				reasons,
				{domain::EventCode::DESTROYED, domain::EventCode::EFFECT_DESTROYED, domain::EventCode::SENT_TO_GRAVEYARD}
			);
		}
		else
		{
			execution::to_graveyard(
				state_.get(),
				events_.get(),
				card,
				reasons,
				{domain::EventCode::DESTROYED, domain::EventCode::SENT_TO_GRAVEYARD}
			);
		}
	}

	template<typename Events>
	auto Movement<Events>::battle_destroy(const state::reference_slot_type card) noexcept -> void
	{
		destroy(card, {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY});
	}

	template<typename Events>
	auto Movement<Events>::return_to_hand(const state::reference_slot_type card, const domain::Reason reason) noexcept -> void
	{
		execution::move_card(
			state_.get(),
			events_.get(),
			card,
			{domain::EventCode::RETURNED_TO_HAND},
			[reason](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
			{
				return modify.move_to_hand(instance, {reason});
			}
		);
	}

	template<typename Events>
	auto Movement<Events>::return_to_extra_deck(const state::reference_slot_type card, const domain::Reason reason) noexcept -> void
	{
		execution::move_card(
			state_.get(),
			events_.get(),
			card,
			{domain::EventCode::SENT_TO_EXTRA_DECK},
			[reason](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
			{
				return modify.move_to_extra_deck(instance, {reason});
			}
		);
	}

	template<typename Events>
	auto Movement<Events>::return_to_deck(const state::reference_slot_type card, const domain::Reason reason, const domain::ReturnDeckPlacement placement) noexcept -> bool
	{
		return execution::move_card(
			state_.get(),
			events_.get(),
			card,
			{domain::EventCode::RETURNED_TO_DECK},
			[reason, placement](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
			{
				if (placement == domain::ReturnDeckPlacement::TOP)
				{
					return modify.move_to_deck_top(instance, {reason});
				}

				return modify.move_to_deck(instance, {reason});
			}
		);
	}

	template<typename Events>
	auto Movement<Events>::banish(const state::reference_slot_type card, const domain::Reason reason, const domain::Position position) noexcept -> void
	{
		execution::move_card(
			state_.get(),
			events_.get(),
			card,
			{domain::EventCode::BANISHED},
			[reason, position](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
			{
				return modify.move_to_banished(instance, {reason}, position);
			}
		);
	}

	template<typename Events>
	auto Movement<Events>::detach_overlay(const state::reference_slot_type host, const state::reference_slot_type material) noexcept -> bool
	{
		return execution::move_card(
			state_.get(),
			events_.get(),
			material,
			{domain::EventCode::SENT_TO_GRAVEYARD},
			[host](state::Modify& modify, state::CardInstance& instance) noexcept -> bool
			{
				return modify.detach_overlay(modify.acquire(host), instance);
			}
		);
	}

	template class Movement<PendingEventList>;
	template class Movement<EventWindowList>;
}
