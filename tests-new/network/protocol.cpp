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

TEST_CASE("network::protocol v1 精确解析编号,拒绝额外字段和越界输入")
{
	const auto answer = decode(R"({"version":1,"type":"reply","request_id":"18446744073709551615","decision":{"session":"9007199254740993","sequence":"1"},"indices":[2,0]})");
	REQUIRE(answer.has_value());
	const auto& request = std::get<Request>(*answer);
	CHECK(request.id == UINT64_MAX);
	const auto& reply = std::get<Reply>(request.payload);
	CHECK(reply.decision.session == 9007199254740993ull);
	CHECK(reply.indices == connection_type::indices_type{2, 0});
	for (const auto text:
	     {
			     R"({"v":1,"type":"ack","seq":"1"})",
			     R"({"version":2,"type":"ack","seq":"1"})",
			     R"({"version":1,"type":"ack","seq":"1","player":"first"})",
			     R"({"version":1,"type":"ack","seq":"1","seq":"2"})",
			     R"({"version":1,"type":"ack","seq":"18446744073709551616"})",
			     R"({"version":1,"type":"ack","seq":1})",
			     R"({"version":1,"type":"expand","request_id":"2","action":"unknown"})",
			     R"({"version":1,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[-1]})",
			     R"({"version":1,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[1.5]})",
			     R"({"version":1,"type":"bind","session":"1","ticket":""})",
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
		CHECK(response.at("version") == 1);
		const auto& encoded = response.at("options");
		CHECK(encoded.at("candidates").size() == 1);
		const nlohmann::json input{{"version", 1}, {"type", "start"}, {"request_id", "1"}, {"catalog", encoded.at("id")}, {"index", 0}};
		const auto decoded = decode(input.dump());
		REQUIRE(decoded.has_value());
		CHECK(std::get<Start>(std::get<Request>(*decoded).payload).catalog == view.id);
	}

	constexpr auto speed = domain::EffectSpeed::QUICK;
	const std::array<flow::PlayerDecisionView::Payload, 6> decisions
	{
			flow::PlayerDecisionView::ChainResponseDecision{.length = 1, .speed = speed, .candidates = {{.source = hand, .effect = effect, .speed = speed}}},
			flow::PlayerDecisionView::AttackReplayDecision{.attacker = field, .candidates = {execution::CancelAttack{}, execution::DirectAttack{}, field}},
			flow::PlayerDecisionView::CardSelectionDecision{.min = 1, .max = 1, .candidates = {hand}},
			flow::PlayerDecisionView::DeckSelectionDecision{.min = 1, .max = 2, .candidates = {effect.code, effect.code}},
			flow::PlayerDecisionView::MonsterLocationDecision{.card = hand, .candidates = {{column}}},
			flow::PlayerDecisionView::MonsterPositionDecision{.card = hand, .candidates = {position}},
	};
	constexpr std::array kinds{"chain_response", "attack_replay", "card_selection", "deck_selection", "monster_location", "monster_position"};
	for (connection_type::index_type i = 0; i < decisions.size(); ++i)
	{
		const auto encoded = encode(flow::PlayerDecisionView{{.session = 1, .sequence = 2}, first, decisions[i]});
		CHECK(encoded.at("kind") == kinds[i]);
		CHECK(encoded.at("id").at("sequence") == "2");
		CHECK_FALSE(encoded.at("candidates").empty());
	}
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
