#include <algorithm>
#include <array>
#include <variant>

#include <cg/flow/duel_session.hpp>

#include "support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using Status = flow::DuelSession::Status;
	using Action = flow::CatalogAction;
}

TEST_CASE("flow::Match 从初始化经目录和玩家答复推进到终局,按权威输入逐步重放")
{
	constexpr domain::CardCode reveal{70500072}, monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reveal, monster});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.seed = 42;
	config.life_points = 1000;
	config.decks[0].assign(10, reveal);
	config.decks[1].assign(10, monster);
	flow::DuelSession live{1, *cards, config};
	flow::DuelSession replay{2, *cards, config};
	flow::PlayerViewBuilder first{domain::Player::FIRST};
	flow::PlayerViewBuilder second{domain::Player::SECOND};

	// 在同一推进边界刷新双方视图,同时检查独立会话的重放进度。
	const auto observe = [&](const Status status, const Status replay_status)
	{
		REQUIRE(status == replay_status);
		CHECK(live.hash() == replay.hash());
		const auto batch = live.take_disclosures();
		CHECK(replay.take_disclosures().size() == batch.size());
		const auto left = live.player_view(first, batch).value();
		const auto right = live.player_view(second, batch).value();
		CHECK(left.turn_player == right.turn_player);
		CHECK(left.phase == right.phase);
		CHECK(left.life_points == right.life_points);
		CHECK(left.outcome.has_value() == (status == Status::FINISHED));
		CHECK(right.outcome.has_value() == (status == Status::FINISHED));
		if (status == Status::WAITING)
		{
			CHECK(left.disclosures.size() == 1);
			CHECK(right.disclosures.size() == 2);
			CHECK_FALSE(live.catalog().has_value());
			CHECK_FALSE(live.snapshot().has_value());
		}
		else
		{
			CHECK(batch.empty());
			CHECK_FALSE(live.pending().has_value());
		}
		if (status == Status::FINISHED)
		{
			for (const auto* view: {&left, &right})
			{
				REQUIRE(view->outcome.has_value());
				CHECK(view->outcome->winner == domain::Player::SECOND);
				CHECK(view->outcome->reason == domain::WinReason::LIFE_POINTS);
				CHECK(view->life_points[0] == 0);
			}
		}
	};
	const auto start = [&](const Action kind, const Status expected = Status::IDLE)
	{
		CAPTURE(kind);
		const auto catalog = live.catalog().value();
		REQUIRE(std::ranges::contains(catalog, kind));
		const auto entries = live.expand(kind).value();
		const auto entry = std::ranges::find(entries, true, &flow::CatalogEntry::available);
		REQUIRE(entry != entries.end());
		REQUIRE(flow::catalog_action_of(entry->action) == kind);
		const auto status = live.start(entry->action).value();
		REQUIRE(status == expected);
		observe(status, replay.start(entry->action).value());
	};

	const auto initial = live.initialize().value();
	REQUIRE(initial == Status::IDLE);
	observe(initial, replay.initialize().value());
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::ACTIVATE, Status::WAITING);
	const auto prompt = live.pending_view(first).value().value();
	CHECK_FALSE(live.pending_view(second).value().has_value());
	const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
	REQUIRE_FALSE(selection.candidates.empty());
	const auto request = replay.pending().value();
	REQUIRE(request.player == prompt.player);
	CHECK(request.id != prompt.id);
	// 普通手牌选择的玩家下标与权威下标一致,重放使用本局请求编号。
	const auto resolved = live.reply_view(first.viewer(), prompt.id, {0}).value();
	REQUIRE(resolved == Status::IDLE);
	observe(resolved, replay.reply(request.player, request.id, {0}).value());
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	REQUIRE(live.player_view(second).value().turn_player == domain::Player::SECOND);
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::NORMAL_SUMMON);
	start(Action::ADVANCE_PHASE);
	start(Action::DECLARE_ATTACK, Status::FINISHED);
	CHECK(live.catalog().value().empty());
	CHECK(live.snapshot().value().random_sequence == replay.snapshot().value().random_sequence);
}
