#include <cg/network/protocol/fields.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using namespace network::protocol;

	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
}

TEST_CASE("network::protocol v4 精确解析编号,拒绝额外字段和越界输入")
{
	const auto answer = decode(R"({"version":4,"type":"reply","request_id":"18446744073709551615","decision":{"session":"9007199254740993","sequence":"1"},"indices":[2,0]})");
	REQUIRE(answer.has_value());
	const auto& request = std::get<Request>(*answer);
	CHECK(request.id == UINT64_MAX);
	const auto& reply = std::get<Reply>(request.payload);
	CHECK(reply.decision.session == 9007199254740993ull);
	const nlohmann::json decision = reply.decision;
	CHECK(decision.at("session") == "9007199254740993");
	CHECK(decision.get<flow::DecisionId>() == reply.decision);
	CHECK(reply.indices == connection_type::indices_type{2, 0});
	for (const auto text:
	     {
			     R"({"v":1,"type":"ack","seq":"1"})",
			     R"({"version":3,"type":"ack","seq":"1"})",
			     R"({"version":4,"type":"ack","seq":"1","player":"first"})",
			     R"({"version":4,"type":"ack","seq":"1","seq":"2"})",
			     R"({"version":4,"type":"ack","seq":"18446744073709551616"})",
			     R"({"version":4,"type":"ack","seq":1})",
			     R"({"version":4,"type":"expand","request_id":"2","action":"unknown"})",
			     R"({"version":4,"type":"start","request_id":"1","catalog":{"session":"1","revision":"01","action":"activate"},"index":0})",
			     R"({"version":4,"type":"start","request_id":"1","catalog":{"session":"1","revision":"1","action":"activate","extra":0},"index":0})",
			     R"({"version":4,"type":"reply","request_id":"1","decision":{"session":"3","sequence":2},"indices":[]})",
			     R"({"version":4,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2","extra":0},"indices":[]})",
			     R"({"version":4,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[-1]})",
			     R"({"version":4,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[1.5]})",
			     R"({"version":4,"type":"bind","session":"1","ticket":""})",
			     "[[[[]]]]",
			     "{}",
			     "{",
	     }
	)
	{
		CAPTURE(text);
		CHECK_FALSE(decode(text).has_value());
	}
}

TEST_CASE("network::protocol 主动候选按名称提交,决策按玩家顺序编码")
{
	constexpr flow::CardLocation hand{.player = first, .zone = domain::Zone::HAND, .column = std::nullopt, .index = 0};
	constexpr flow::CardLocation field{.player = second, .zone = domain::Zone::MONSTER, .column = domain::FieldColumn::C2, .index = std::nullopt};
	constexpr auto column = domain::FieldColumn::C1;
	constexpr auto position = domain::Position::FACE_DOWN_DEFENSE;
	constexpr dsl::EffectRef effect{.code = domain::CardCode{123}, .index = 0};

	const std::array<flow::PlayerActionView::Candidate, 8> candidates
	{
			flow::PlayerActionView::AdvancePhase{},
			flow::PlayerActionView::Summon{.card = hand, .column = column, .tributes = {field}},
			flow::PlayerActionView::Summon{.card = hand, .column = column, .tributes = {}},
			flow::PlayerActionView::FlipSummon{field},
			flow::PlayerActionView::ChangePosition{.card = field, .position = position},
			flow::PlayerActionView::DeclareAttack{.attacker = field, .target = std::nullopt},
			flow::PlayerActionView::Activate{.card = hand, .effect = effect},
			flow::PlayerActionView::SetSpellTrap{.card = hand, .placement = domain::SpellTrapPlacement{.column = column, .position = position}},
	};
	for (connection_type::index_type i = 0; i < candidates.size(); ++i)
	{
		const flow::PlayerActionView view{.id = {.session = 91, .revision = 4, .action = actions[i].action}, .player = first, .candidates = {candidates[i]}};
		const auto response = nlohmann::json::parse(options(1, view));
		CHECK(response.at("version") == 4);
		const auto& encoded = response.at("options");
		CHECK(encoded.at("candidates").size() == 1);
		const nlohmann::json input{{"version", 4}, {"type", "start"}, {"request_id", "1"}, {"catalog", encoded.at("id")}, {"index", 0}};
		const auto decoded = decode(input.dump());
		REQUIRE(decoded.has_value());
		CHECK(std::get<Start>(std::get<Request>(*decoded).payload).catalog == view.id);
	}

	constexpr auto speed = domain::EffectSpeed::QUICK;
	using Order = flow::PlayerDecisionView::TriggerOrderDecision;
	const Order::Choice trigger
	{
			.source = field,
			.effect = effect,
			.event = dsl::PeriodRef{domain::DamageStep::START},
			.chain_link = 0,
			.player = std::nullopt,
			.amount = std::nullopt,
	};
	const std::array<flow::PlayerDecisionView::Payload, 6> decisions
	{
			flow::PlayerDecisionView::ChainResponseDecision{.length = 0, .speed = speed, .has_hint = true, .candidates = {{.source = hand, .effect = effect, .speed = speed}}},
			flow::PlayerDecisionView::AttackReplayDecision{.attacker = field, .candidates = {execution::CancelAttack{}, execution::DirectAttack{}, field}},
			flow::PlayerDecisionView::CardSelectionDecision{.min = 1, .max = 1, .candidates = {hand, flow::PlayerDecisionView::DeckCard{effect.code}}},
			flow::PlayerDecisionView::FieldLocationDecision{.card = hand, .candidates = {field}},
			flow::PlayerDecisionView::MonsterPositionDecision{.card = hand, .candidates = {position}},
			Order{.optional = false, .candidates = {trigger}},
	};
	constexpr std::array kinds{"chain_response", "attack_replay", "card_selection", "field_location", "monster_position", "trigger_order"};
	for (connection_type::index_type i = 0; i < decisions.size(); ++i)
	{
		const nlohmann::json encoded = flow::PlayerDecisionView{{.session = 1, .sequence = 2}, first, decisions[i]};
		CHECK(encoded.at("kind") == kinds[i]);
		CHECK(encoded.at("id").at("sequence") == "2");
		CHECK_FALSE(encoded.at("candidates").empty());
		if (std::holds_alternative<flow::PlayerDecisionView::ChainResponseDecision>(decisions[i]))
		{
			CHECK(encoded.at("has_hint") == true);
		}
		else
		{
			CHECK_FALSE(encoded.contains("has_hint"));
		}
		if (std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(decisions[i]))
		{
			const nlohmann::json expected = nlohmann::json::array({{{"zone", "hand"}, {"player", "first"}, {"index", 0}}, {{"zone", "deck"}, {"code", 123}}});
			CHECK(encoded.at("candidates") == expected);
			CHECK(encoded.at("min") == 1);
			CHECK(encoded.at("max") == 1);
		}
		if (std::holds_alternative<Order>(decisions[i]))
		{
			CHECK(encoded.at("optional") == false);
			CHECK(encoded.at("candidates").front().at("event") == "damage_step_start");
		}
	}
}

TEST_CASE("network::protocol 对手抽卡只提供诱发摘要,替换抽到的卡不改变整条消息")
{
	using Action = flow::CatalogAction;
	constexpr domain::CardCode watcher{70500060}, draw{70500004}, monster{70500001}, other{70500002};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{watcher, draw, monster, other}).value();
	const auto observe = [&](const domain::CardCode hidden)
	{
		flow::DuelConfig config{};
		config.decks[0].assign(10, hidden);
		config.decks[1].assign(10, monster);
		service::MatchDriver driver{9, cards, config};
		REQUIRE(driver.initialize().has_value());
		auto setup = driver.snapshot().value();
		setup.phase = domain::Phase::MAIN_1;
		setup.state.cards.at(setup.state.player_boards[0].selection_order.front()).code = draw;
		auto& observer = setup.state.cards.at(setup.state.player_boards[1].selection_order.front());
		observer.code = watcher;
		observer.placement = domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK};
		REQUIRE(driver.restore(setup).has_value());
		const auto action = driver.expand(first, Action::ACTIVATE).value().value();
		const auto placement = driver.start(first, action.id, 0).value();
		const auto result = driver.reply(first, placement.first.pending.value()->id, {0}).value();
		CHECK_FALSE(result.first.pending.value().has_value());
		const auto message = nlohmann::json::parse(update(9, {1, result.second}));
		const auto& prompt = message.at("pending");
		CHECK(prompt.at("kind") == "trigger_order");
		CHECK(prompt.at("optional") == true);
		REQUIRE(prompt.at("candidates").size() == 2);
		const nlohmann::json expected
		{
				{"source", {{"zone", "monster"}, {"column", 1}, {"player", "second"}}},
				{"effect", {{"code", 70500060}, {"index", 0}}},
				{"event", "card_drawn"},
				{"chain_link", 1},
				{"player", "first"},
				{"amount", 1}
		};
		CHECK(prompt.at("candidates").front() == expected);
		return message;
	};
	CHECK(observe(monster) == observe(other));
}

TEST_CASE("network::protocol 替换对方隐藏手牌后本席消息相同,无法表达的待答只报告原因")
{
	test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	constexpr domain::CardCode monster{70500001}, reveal{70500072}, broken{70500049};
	const auto cards = environment.library.build(std::array{monster, reveal, broken}).value();
	const auto opening = [&](const domain::CardCode hidden)
	{
		flow::DuelConfig config{};
		config.decks[0].assign(10, monster);
		config.decks[1].assign(10, hidden);
		service::MatchDriver driver{1, cards, config};
		auto initial = driver.initialize().value();
		initial.first.pending = std::unexpected{domain::RejectReason::UNSUPPORTED_DECISION_VIEW};
		const auto left = nlohmann::json::parse(update(1, {1, initial.first}));
		const auto right = nlohmann::json::parse(update(1, {1, initial.second}));
		CHECK(left.at("pending_error") == "unsupported_decision_view");
		CHECK_FALSE(right.contains("pending_error"));
		CHECK(right.dump().find(std::to_string(std::to_underlying(hidden))) != std::string::npos);
		return left;
	};
	CHECK(opening(reveal) == opening(broken));
}
