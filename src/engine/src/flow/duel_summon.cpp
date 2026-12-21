#include <cg/flow/duel.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/enum.hpp>
#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/normal_summon.hpp>
#include <cg/flow/normal_summon_procedure.hpp>

namespace cg::flow
{
	auto Duel::normal_summon_checks(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const std::span<const state::reference_slot_type> tributes
	) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "summon requires main phase");
		}

		if (!normal_summon_remaining())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "already normal summoned this turn");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		const auto rules = normal_summon_rules();

		if (!handles_.handle_of(card).has_value() || !rules.eligible(card))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster cannot be normal summoned");
		}
		if (const auto check = rules.check_placement(card, column, tributes);
			!check)
		{
			return fail(check.error(), "invalid summon placement or tributes");
		}

		return {};
	}

	auto Duel::place_normal_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const domain::NormalSummonType type,
		state::reference_slots_type tributes
	) noexcept -> execution::Task<result_type<>>
	{
		turn_state_.normal_summoned = true;

		const auto from = card.get().placement();
		const NormalSummonChoice choice
		{
				.player = turn_.turn_player(),
				.card = card,
				.position = type == domain::NormalSummonType::SET ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK,
				.consume_turn_limit = true,
		};

		const NormalSummonProcedure procedure{state_, executor_.state_resolver(), decisions_};
		execution::PendingEventList events{};
		if (!co_await procedure.place(choice, tributes, events, column))
		{
			co_return fail(domain::RejectReason::INVALID_TARGET, "failed to place monster");
		}

		execution::EventWindowList windows{};
		windows.append_range(events | std::views::as_rvalue);
		if (type == domain::NormalSummonType::SET)
		{
			co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
		}

		const auto method = tributes.empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
		co_return co_await finish_summon(card, method, from, std::move(windows), tributes);
	}

	auto Duel::resolve_summon(
		const state::reference_slot_type card,
		const domain::SummonMethod method,
		const domain::Placement& from,
		execution::EventWindowList& windows,
		result_type<>& decision,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> execution::Task<result_type<>>
	{
		// 解放或原链处理仍能引发诱发,召唤宣言已越过它们的即时响应时点
		windows.break_effect();

		const auto flip = method == domain::SummonMethod::FLIP;
		const auto declared = flip ? domain::EventCode::FLIP_SUMMON_DECLARED : domain::EventCode::NORMAL_SUMMON_DECLARED;
		const state::CardRelation relation{card};

		// 召唤之际只建立一条响应链
		// 先确定召唤结果,再统一处理连锁产生的事件
		execution::Chain chain{};
		const auto before = windows.size();
		domain::EventCode negated;
		{
			utility::ScopedValue saved{current_windows_, execution::EventWindowList{}};
			const auto& declaration = current_windows_.emplace_back(declared, card);
			negated = *summon_negated_event(declaration);

			if (auto opened = co_await run_chain_window(
					{
							.chain = chain,
							.priority = Priority{turn_.turn_player()},
							.exiting_phase = std::nullopt
					}
				);
				!opened && decision)
			{
				decision = std::move(opened);
			}
		}

		if (!chain.empty())
		{
			if (auto settled = co_await settle_chain(chain, windows, decision);
				!settled || outcome_.has_value())
			{
				co_return settled;
			}
		}

		const auto still_present = relation.related() && state::is_monster_zone(card);
		const auto failed =
				!chain.empty() && std::ranges::any_of(
					std::span{windows}.subspan(before),
					[negated, card](const execution::EventWindow& window) noexcept -> bool
					{
						return window.source == dsl::TriggerSource{negated} && window.payload.sole_card() == &card.get();
					}
				);

		state::Modify modify{state_};
		if (still_present && failed)
		{
			// 只无效而未移走时才按规则送墓,保留效果破坏的原因和事件
			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}
		else if (still_present)
		{
			// 宣言后的响应链可能又产生了事件
			// 召唤成功时,这些事件也已越过即时响应时点
			windows.break_effect();

			// 召唤成立后才记录召唤方式与素材,无效时保留此前的正规召唤经历
			modify.set_summon_record(
				modify.acquire(card),
				executor_.state_resolver().card_subtypes(card),
				card.get().controller(),
				method,
				from,
				state::reference_slots_type{tributes.begin(), tributes.end()}
			);
			if (flip)
			{
				windows.emplace_back(domain::EventCode::FLIP, card);
			}
			windows.emplace_back(flip ? domain::EventCode::FLIP_SUMMON_SUCCESS : domain::EventCode::NORMAL_SUMMON_SUCCESS, card).same_batch = flip;
		}

		co_return {};
	}

	auto Duel::finish_summon(
		const state::reference_slot_type card,
		const domain::SummonMethod method,
		const domain::Placement& from,
		execution::EventWindowList windows,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> execution::Task<result_type<>>
	{
		result_type<> decision{};
		if (auto summoned = co_await resolve_summon(card, method, from, windows, decision, tributes);
			!summoned)
		{
			co_return summoned;
		}
		const auto result = co_await open_timing(windows, FreeChain::TURN_PLAYER);
		co_return decision ? result : decision;
	}

	auto Duel::place_additional_normal_summon(
		const NormalSummonChoice& summon,
		execution::PendingEventList& events
	) noexcept -> execution::Task<std::optional<state::reference_slots_type>>
	{
		// 同一效果可能有多个请求,轮到这次手续时再核对剩余次数
		if (summon.consume_turn_limit && turn_state_.normal_summoned)
		{
			co_return std::nullopt;
		}

		const NormalSummonProcedure procedure{state_, executor_.state_resolver(), decisions_};
		auto tributes = co_await procedure.select_tributes(summon);
		if (!tributes)
		{
			co_return std::nullopt;
		}
		if (summon.consume_turn_limit)
		{
			turn_state_.normal_summoned = true;
		}
		if (!co_await procedure.place(summon, *tributes, events))
		{
			co_return std::nullopt;
		}

		co_return tributes;
	}

	auto Duel::change_position_task(const state::reference_slot_type card, const domain::Position position) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_change_position(card, position);
			!check)
		{
			co_return check;
		}

		state::Modify modify{state_};

		const auto flipped = modify.change_position(modify.acquire(card), position);

		execution::EventWindowList windows{};
		windows.emplace_back(domain::EventCode::POSITION_CHANGED, card);

		if (flipped)
		{
			windows.emplace_back(domain::EventCode::FLIP, card).same_batch = true;
		}

		co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
	}

	auto Duel::flip_summon_task(const state::reference_slot_type card) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_flip_summon(card);
			!check)
		{
			co_return check;
		}

		state::Modify modify{state_};

		const auto from = card.get().placement();
		modify.flip_summon(modify.acquire(card));
		co_return co_await finish_summon(card, domain::SummonMethod::FLIP, from);
	}

	auto Duel::normal_summon_remaining() const noexcept -> bool
	{
		return !turn_state_.normal_summoned;
	}

	auto Duel::normal_summon_rules() const noexcept -> execution::NormalSummonRules
	{
		return {state_, executor_.state_resolver(), turn_.turn_player()};
	}

	auto Duel::normal_summon_requirements(const state::reference_slot_type card) const noexcept -> execution::NormalSummonRequirementList
	{
		return executor_.state_resolver().normal_summon_requirements(card.get().controller(), card);
	}

	auto Duel::can_normal_summon(const state::reference_slot_type card, const domain::FieldColumn column) const noexcept -> result_type<>
	{
		return normal_summon_checks(card, column, {});
	}

	auto Duel::can_tribute_summon(const state::reference_slot_type card, const domain::FieldColumn column, const std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>
	{
		if (tributes.empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "tribute summon requires tributes");
		}

		return normal_summon_checks(card, column, tributes);
	}

	auto Duel::can_change_position(const state::reference_slot_type card, const domain::Position position) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "position change requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your monster");
		}

		if (state::zone_of(card) != domain::Zone::MONSTER || !state::is_face_up(card.get()) || !state::is_defense(card.get()) && !state::is_attack(card.get()))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only a face-up monster on the field can change position");
		}

		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::WRONG_POSITION, "position change only supports face-up attack/defense");
		}

		if (state::is_face_up_attack(card.get()) && position == domain::Position::FACE_UP_ATTACK || state::is_face_up_defense(card.get()) && position == domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "already in that position");
		}

		if (card.get().summoned())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "entered the field this turn");
		}

		if (card.get().position_changed())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "position already changed this turn");
		}

		if (card.get().has_attacked())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster already attacked");
		}

		return {};
	}

	auto Duel::can_flip_summon(const state::reference_slot_type card) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "flip summon requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your monster");
		}

		if (state::zone_of(card) != domain::Zone::MONSTER || !state::is_face_down(card.get()))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "flip summon requires a face-down monster on the field");
		}

		// 本回合盖放的不能反转召唤
		if (card.get().summoned())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster was set this turn");
		}

		return {};
	}

	auto Duel::normal_summon(const state::reference_slot_type card, const domain::FieldColumn column, const bool setting) noexcept -> result_type<>
	{
		if (auto check = can_normal_summon(card, column);
			!check)
		{
			return check;
		}

		const auto type = setting ? domain::NormalSummonType::SET : domain::NormalSummonType::SUMMON;
		return decisions_.run(place_normal_summon(card, column, type, {}));
	}

	auto Duel::tribute_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const bool setting,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> result_type<>
	{
		if (auto check = can_tribute_summon(card, column, tributes);
			!check)
		{
			return check;
		}

		const auto type = setting ? domain::NormalSummonType::SET : domain::NormalSummonType::SUMMON;
		return decisions_.run(place_normal_summon(card, column, type, {tributes.begin(), tributes.end()}));
	}

	auto Duel::change_position(const state::reference_slot_type card, const domain::Position position) noexcept -> result_type<>
	{
		return decisions_.run(change_position_task(card, position));
	}

	auto Duel::flip_summon(const state::reference_slot_type card) noexcept -> result_type<>
	{
		return decisions_.run(flip_summon_task(card));
	}
}
