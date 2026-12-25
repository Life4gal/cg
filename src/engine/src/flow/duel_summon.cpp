#include <cg/flow/duel.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/movement.hpp>
#include <cg/execution/summon/normal_summon_rules.hpp>

namespace cg::flow
{
	namespace
	{
		class SummonEvents
		{
		public:
			domain::EventCode declared;
			domain::EventCode success;
		};

		[[nodiscard]] constexpr auto summon_events(const domain::SummonMethod method) noexcept -> SummonEvents
		{
			using enum domain::EventCode;

			if (method == domain::SummonMethod::NORMAL || method == domain::SummonMethod::TRIBUTE)
			{
				return {.declared = NORMAL_SUMMON_DECLARED, .success = NORMAL_SUMMON_SUCCESS};
			}

			if (method == domain::SummonMethod::FLIP)
			{
				return {.declared = FLIP_SUMMON_DECLARED, .success = FLIP_SUMMON_SUCCESS};
			}

			return {.declared = SPECIAL_SUMMON_DECLARED, .success = SPECIAL_SUMMON_SUCCESS};
		}
	}

	auto Duel::check_summon_phase() const noexcept -> result_type<>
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

		return {};
	}

	auto Duel::check_normal_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const std::span<const state::reference_slot_type> tributes
	) const noexcept -> result_type<>
	{
		if (auto check = check_summon_phase();
			!check)
		{
			return check;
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

	auto Duel::start_summon(SummonPlan plan) noexcept -> execution::Task<result_type<>>
	{
		execution::EventWindowList windows{};
		result_type<> decision{};
		if (auto result = co_await execute_summon(plan, SummonDeclaration{.windows = windows, .decision = decision});
			!result.has_value() || outcome_.has_value())
		{
			co_return result;
		}

		const auto result = co_await open_timing(windows, FreeChain::TURN_PLAYER);
		co_return decision ? result : decision;
	}

	auto Duel::execute_summon(SummonPlan& plan, const SummonTiming timing) noexcept -> execution::Task<result_type<>>
	{
		// 连锁中直接追加到本环,保留素材与此前事件的时点关系
		execution::PendingEventList local_events{};
		auto* declaration = std::get_if<SummonDeclaration>(&timing);
		auto& events = declaration ? local_events : std::get<std::reference_wrapper<execution::PendingEventList>>(timing).get();
		auto placed = co_await place_summon(plan, events);
		if (!placed.has_value())
		{
			co_return std::unexpected{std::move(placed.error())};
		}

		if (std::holds_alternative<SummonSkipped>(*placed))
		{
			co_return {};
		}

		if (declaration)
		{
			// 宣言会统一截断此前事件的时点,盖放则须保留本次 MONSTER_SET
			if (std::holds_alternative<SummonSet>(*placed))
			{
				declaration->windows.get().break_effect();
			}

			declaration->windows.get().append_range(events | std::views::as_rvalue);
		}

		// 盖放已经产生了事件,没有召唤宣言和成功记录
		auto* attempt = std::get_if<SummonAttempt>(&*placed);
		if (!attempt)
		{
			co_return {};
		}

		if (declaration)
		{
			co_return co_await resolve_summon(std::move(*attempt), declaration->windows, declaration->decision);
		}

		const auto success = record_summon_success(*attempt);
		events.emplace_back(success, attempt->card);

		co_return {};
	}

	auto Duel::resolve_summon(SummonAttempt attempt, execution::EventWindowList& windows, result_type<>& decision) noexcept -> execution::Task<result_type<>>
	{
		// 解放或原链处理仍能引发诱发,召唤宣言已越过它们的即时响应时点
		windows.break_effect();

		const auto card = attempt.card;
		const auto events = summon_events(attempt.method);
		const state::CardRelation relation{card};

		// 召唤之际只建立一条响应链
		// 先确定召唤结果,再统一处理连锁产生的事件
		execution::Chain chain{};
		const auto before = windows.size();
		domain::EventCode negated;
		{
			utility::ScopedValue saved{current_windows_, execution::EventWindowList{}};
			const auto& declaration = current_windows_.emplace_back(events.declared, card);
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

		if (still_present && failed)
		{
			// 只无效而未移走时才按规则送墓,保留效果破坏的原因和事件
			execution::Movement movement{state_, windows};

			const auto first = windows.size();
			movement.send_to_graveyard(card, {domain::Reason::RULE});
			windows.group_from(first);
		}
		else if (still_present)
		{
			// 宣言后的响应链可能又产生了事件
			// 召唤成功时,这些事件也已越过即时响应时点
			windows.break_effect();

			// 召唤成立后才记录召唤方式与素材,无效时保留此前的正规召唤经历
			const auto success = record_summon_success(attempt);
			const auto flip = attempt.method == domain::SummonMethod::FLIP;
			if (flip)
			{
				windows.emplace_back(domain::EventCode::FLIP, card);
			}
			windows.emplace_back(success, card).same_batch = flip;
		}

		co_return {};
	}

	auto Duel::record_summon_success(SummonAttempt& attempt) noexcept -> domain::EventCode
	{
		state::Modify modify{state_};

		const auto card = attempt.card;
		modify.set_summon_record(
			modify.acquire(card),
			executor_.state_resolver().effective_subtypes(card),
			card.get().controller(),
			attempt.method,
			attempt.from,
			std::move(attempt.materials)
		);

		// 次数只在召唤成立后登记,与是否开放宣言窗口无关
		if (attempt.limit)
		{
			const auto player = turn_.turn_player();
			if (const auto* rule = std::get_if<dsl::SummonProcedureRef>(&*attempt.limit))
			{
				turn_state_.limited_special_summons[std::to_underlying(player)].push_back(rule->code);
			}
			else
			{
				const auto& effect = *executor_.card_set().find_effect(std::get<dsl::EffectRef>(*attempt.limit));

				modify.record_use(state::CardRelation{card}, player, effect);
				modify.finish_use(modify.acquire(card), player, effect, false);
			}
		}

		return summon_events(attempt.method).success;
	}

	auto Duel::change_position_task(const state::reference_slot_type card, const domain::Position position) noexcept -> execution::Task<result_type<>>
	{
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
		return check_normal_summon(card, column, {});
	}

	auto Duel::can_tribute_summon(const state::reference_slot_type card, const domain::FieldColumn column, const std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>
	{
		if (tributes.empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "tribute summon requires tributes");
		}

		return check_normal_summon(card, column, tributes);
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

		if (!state::is_monster_zone(card) || !state::is_face_up(card.get()) || !state::is_defense(card.get()) && !state::is_attack(card.get()))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only a face-up monster on the field can change position");
		}

		if (!executor_.state_resolver().origin_monster_link_marker(card).empty())
		{
			return fail(domain::RejectReason::WRONG_POSITION, "link monsters cannot change position");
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
		if (auto check = check_summon_phase();
			!check)
		{
			return check;
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your monster");
		}

		if (!state::is_monster_zone(card) || !state::is_face_down(card.get()) || !executor_.state_resolver().origin_monster_link_marker(card).empty())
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
		return decisions_.run(start_summon(normal_summon_plan(card, column, type, {})));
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
		return decisions_.run(start_summon(normal_summon_plan(card, column, type, {tributes.begin(), tributes.end()})));
	}

	auto Duel::change_position(const state::reference_slot_type card, const domain::Position position) noexcept -> result_type<>
	{
		if (auto check = can_change_position(card, position);
			!check)
		{
			return check;
		}

		return decisions_.run(change_position_task(card, position));
	}

	auto Duel::flip_summon(const state::reference_slot_type card) noexcept -> result_type<>
	{
		if (auto check = can_flip_summon(card);
			!check)
		{
			return check;
		}

		return decisions_.run(start_summon(FlipSummonPlan{card}));
	}
}
