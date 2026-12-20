#include <cg/flow/duel.hpp>

#include <algorithm>
#include <tuple>

#include <cg/utility/enum.hpp>
#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	auto Duel::build_decks() noexcept -> void
	{
		state::Modify modify{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			// 主卡组
			for (const auto code: config_.decks[std::to_underlying(player)])
			{
				auto& card = state_.create_card(player, code);
				handles_.assign(card);

				modify.move_to_deck_top(card, {domain::Reason::RULE});
			}

			// 主卡组需要洗牌
			modify.shuffle_deck(player, random_);

			// 额外卡组
			for (const auto code: config_.extra_decks[std::to_underlying(player)])
			{
				auto& card = state_.create_card(player, code);
				handles_.assign(card);

				modify.move_to_extra_deck(card, {domain::Reason::RULE});
			}
		}
	}

	auto Duel::draw_initial_hands() noexcept -> void
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			const auto peek_result = query.deck_peek(player, config_.hand_size);
			LIBASSERT_DEBUG_ASSERT(!peek_result.insufficient());

			const auto cards = modify.draw_cards(peek_result);
			std::ignore = cards;
		}
	}

	auto Duel::begin_turn() noexcept -> execution::Task<result_type<>>
	{
		state::Modify modify{state_};

		const auto turn_id = turn_.turn_id();

		modify.set_turn_id(turn_id);
		turn_state_ = TurnState{};

		// 回合内标记(不可攻击/已攻击/形态变更/反转召唤/本回合出场)在回合边界清空
		modify.clear_turn_flags();

		co_return co_await enter_draw_phase();
	}

	auto Duel::open_current_phase_window() noexcept -> execution::Task<result_type<>>
	{
		const execution::EventWindow window{dsl::PeriodRef{turn_.phase()}};

		if (turn_.phase() == domain::Phase::END)
		{
			// 阶段入口的必发只收集一次
			// 选发由持有优先权的玩家逐次决定,可以和快速效果一起选择
			if (auto opened = co_await open_timing({&window, 1});
				!opened || outcome_.has_value())
			{
				co_return opened;
			}

			auto holder = turn_.turn_player();
			for (std::size_t round = 0; round < max_timing_rounds; round += 1)
			{
				execution::Chain chain{};
				utility::ScopedValue saved{current_windows_, {window}};

				auto resolved = co_await resolve_chain(
					{
							.chain = chain,
							.priority = Priority{holder},
							.exiting_phase = std::nullopt
					}
				);
				if (!resolved || outcome_.has_value() || chain.empty())
				{
					co_return resolved;
				}

				// 链后事件和快速效果机会都结束后,由刚才开链的玩家继续决定阶段动作
				holder = chain.front().controller();
			}
			co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "end phase rounds exceeded");
		}

		// 主要阶段由回合玩家直接选择动作,时点有诱发入链才进入响应
		if (domain::is_main_phase(turn_.phase()))
		{
			co_return co_await open_timing({&window, 1});
		}

		co_return co_await open_timing({&window, 1}, FreeChain::TURN_PLAYER);
	}

	auto Duel::enter_draw_phase() noexcept -> execution::Task<result_type<>>
	{
		// 先手第一回合不通常抽卡,仍有抽卡阶段的响应窗口
		if (turn_.is_first_turn())
		{
			co_return co_await open_current_phase_window();
		}

		const state::Query query{state_};
		state::Modify modify{state_};

		const auto turn_player = turn_.turn_player();
		const auto peek_result = query.deck_peek(turn_player, 1);
		if (peek_result.insufficient())
		{
			settle_losses({turn_player}, domain::WinReason::DECK_OUT);

			co_return {};
		}

		auto cards = modify.draw_cards(peek_result);
		const auto amount = static_cast<execution::EventPayload::value_type>(cards.size());

		std::vector<execution::EventWindow> windows{};
		windows.emplace_back(dsl::PeriodRef{domain::Phase::DRAW});
		windows.emplace_back(domain::EventCode::CARD_DRAWN, std::move(cards), turn_player, amount).same_batch = true;

		co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
	}

	auto Duel::enforce_hand_limit() noexcept -> execution::Task<result_type<>>
	{
		const auto player = turn_.turn_player();

		const state::Query query{state_};
		// 调整弃牌可能引发检索等效果,处理完按新的手牌数重新检查
		for (std::size_t round = 0; ; ++round)
		{
			const auto hand = query.collect_zone_card(player, domain::Zone::HAND);

			if (hand.size() <= max_hand_count)
			{
				co_return {};
			}

			if (round == max_timing_rounds)
			{
				co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "hand adjustment rounds exceeded");
			}

			const auto excess = hand.size() - max_hand_count;
			const auto chosen = co_await decisions_.ask<execution::CardSelectionDecision>(
				{
						.player = player,
						.kind = execution::CardSelectionKind::ORDINARY,
						.min = excess,
						.max = excess,
						.candidates = hand
				}
			);

			if (!chosen.has_value())
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "hand limit discard selection rejected");
			}

			state::Modify modify{state_};

			execution::EventWindowList windows{};
			for (const auto card: *chosen)
			{
				modify.move_to_graveyard(modify.acquire(card), {domain::Reason::DISCARD, domain::Reason::RULE});

				windows.emplace_back(domain::EventCode::DISCARDED, card);
				windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
			}

			windows.group_from(0);
			if (auto adjusted = co_await open_timing(windows, FreeChain::NONE);
				!adjusted || outcome_.has_value())
			{
				co_return adjusted;
			}
		}
	}

	auto Duel::settle_life_points() noexcept -> bool
	{
		const state::Query query{state_};

		return settle_losses(query.players_without_life_points(), domain::WinReason::LIFE_POINTS);
	}

	auto Duel::settle_losses(const utility::EnumMask<domain::Player> losers, const domain::WinReason reason) noexcept -> bool
	{
		if (losers.empty())
		{
			return false;
		}

		std::optional<domain::Player> winner{};
		if (losers.size() == 1)
		{
			winner = domain::opponent_of(*losers.begin());
		}

		outcome_ = Outcome{.winner = winner, .reason = reason};

		return true;
	}

	auto Duel::priority_holder() const noexcept -> std::optional<domain::Player>
	{
		if (!chain_window_.has_value())
		{
			return std::nullopt;
		}

		const auto player = chain_window_->priority.holder_player();
		return player;
	}

	auto Duel::initialize_task() noexcept -> execution::Task<result_type<>>
	{
		if (initialized_)
		{
			co_return fail(domain::RejectReason::ALREADY_PERFORMED, "duel already initialized");
		}

		build_decks();
		draw_initial_hands();

		state::Modify modify{state_};

		modify.set_life_points(domain::Player::FIRST, config_.life_points);
		modify.set_life_points(domain::Player::SECOND, config_.life_points);

		initialized_ = true;

		co_return co_await begin_turn();
	}

	auto Duel::advance_phase_task(const std::optional<domain::Phase> destination) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_advance_phase(destination);
			!check)
		{
			co_return check;
		}

		// 主要阶段和战斗阶段还有主动动作
		// 请求退出即回合玩家放过,对方发动则回到原阶段
		// 抽卡、准备和结束阶段已在阶段窗口询问过双方
		if (domain::is_main_phase(turn_.phase()) || turn_.phase() == domain::Phase::BATTLE)
		{
			execution::Chain chain{};
			ChainWindow window
			{
					.chain = chain,
					.priority = Priority{turn_.turn_player()},
					.exiting_phase = std::nullopt
			};
			window.priority.pass();
			if (domain::is_main_phase(turn_.phase()))
			{
				window.exiting_phase = turn_.phase();
			}

			if (auto resolved = co_await resolve_chain(window);
				!resolved || !chain.empty())
			{
				co_return resolved;
			}
		}

		if (turn_.phase() != domain::Phase::END)
		{
			if (const auto advanced = destination ? turn_.advance_phase(*destination) : turn_.advance_phase();
				!advanced)
			{
				co_return fail(domain::RejectReason::WRONG_PHASE, "cannot enter requested phase");
			}

			co_return co_await open_current_phase_window();
		}

		if (auto adjusted = co_await enforce_hand_limit();
			!adjusted || outcome_.has_value())
		{
			co_return adjusted;
		}

		// 已是END:结束回合并开启下一回合
		if (!turn_.end_turn())
		{
			co_return fail(domain::RejectReason::WRONG_PHASE, "cannot end turn");
		}

		co_return co_await begin_turn();
	}

	Duel::Duel(content::CardSet cards, execution::DecisionDriver decisions, DuelConfig config)
		: config_{std::move(config)},
		  initialized_{false},
		  turn_{config_.first},
		  state_{},
		  random_{config_.seed},
		  decisions_{std::move(decisions)},
		  executor_{state_, random_, decisions_, std::move(cards)},
		  handles_{},
		  pending_attack_{nullptr},
		  turn_state_{},
		  outcome_{std::nullopt} {}

	auto Duel::initialize() noexcept -> result_type<>
	{
		return decisions_.run(initialize_task());
	}

	auto Duel::initialized() const noexcept -> bool
	{
		return initialized_;
	}

	auto Duel::state() const noexcept -> const state::State&
	{
		return state_;
	}

	auto Duel::handles() const noexcept -> const HandleTable&
	{
		return handles_;
	}

	auto Duel::turn() const noexcept -> const Turn&
	{
		return turn_;
	}

	auto Duel::outcome() const noexcept -> const std::optional<Outcome>&
	{
		return outcome_;
	}

	auto Duel::chain() const noexcept -> const execution::Chain&
	{
		const static execution::Chain empty{};
		return chain_window_.has_value() ? chain_window_->chain.get() : empty;
	}

	auto Duel::can_advance_phase(const std::optional<domain::Phase> destination) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (chain_window_.has_value())
		{
			return fail(domain::RejectReason::WRONG_PHASE, "cannot advance phase during a chain window");
		}

		if (destination && !std::ranges::contains(turn_.next_phases(), *destination))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "invalid phase destination");
		}

		return {};
	}

	auto Duel::advance_phase(const std::optional<domain::Phase> destination) noexcept -> result_type<>
	{
		return decisions_.run(advance_phase_task(destination));
	}
}
