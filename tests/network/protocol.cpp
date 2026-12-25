#include <cg/client/session.hpp>
#include <cg/protocol/message.hpp>
#include <cg/service/match_driver.hpp>

#include <nlohmann/json.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using namespace protocol;

	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
}

TEST_CASE("network::protocol v14 精确解析编号,拒绝额外字段和越界输入")
{
	const auto answer = decode(R"({"version":14,"type":"reply","request_id":"18446744073709551615","decision":{"session":"9007199254740993","sequence":"1"},"indices":[2,0]})");
	REQUIRE(answer.has_value());
	const auto& request = std::get<Request>(*answer);
	CHECK(request.id == UINT64_MAX);
	const auto& reply = std::get<Reply>(request.payload);
	CHECK(reply.decision.session == 9007199254740993ull);
	const auto encoded = encode(*answer);
	REQUIRE(encoded.has_value());
	const auto decision = nlohmann::json::parse(*encoded).at("decision");
	CHECK(decision.at("session") == "9007199254740993");
	CHECK(std::get<Reply>(std::get<Request>(decode(*encoded).value()).payload).decision == reply.decision);
	CHECK(reply.indices == indices_type{2, 0});
	for (const auto text:
	     {
			     R"({"v":1,"type":"ack","seq":"1"})",
			     R"({"version":13,"type":"ack","seq":"1"})",
			     R"({"version":14,"type":"ack","seq":"1","player":"first"})",
			     R"({"version":14,"type":"ack","seq":"1","seq":"2"})",
			     R"({"version":14,"type":"ack","seq":"18446744073709551616"})",
			     R"({"version":14,"type":"ack","seq":1})",
			     R"({"version":14,"type":"expand","request_id":"2","action":"unknown"})",
			     R"({"version":14,"type":"start","request_id":"1","action_id":{"session":"1","revision":"01"},"action":{"kind":"advance_phase","destination":"standby"}})",
			     R"({"version":14,"type":"start","request_id":"1","action_id":{"session":"1","revision":"1","extra":0},"action":{"kind":"advance_phase","destination":"standby"}})",
			     R"({"version":14,"type":"reply","request_id":"1","decision":{"session":"3","sequence":2},"indices":[]})",
			     R"({"version":14,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2","extra":0},"indices":[]})",
			     R"({"version":14,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[-1]})",
			     R"({"version":14,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[1.5]})",
			     R"({"version":14,"type":"bind","session":"1","ticket":""})",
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

TEST_CASE("network::protocol 主动动作按完整参数提交,决策按玩家顺序编码")
{
	constexpr flow::CardLocation hand{.player = first, .zone = domain::Zone::HAND, .column = std::nullopt, .index = 0};
	constexpr flow::CardLocation field{.player = second, .zone = domain::Zone::MONSTER, .column = domain::FieldColumn::C2, .index = std::nullopt};
	constexpr auto column = domain::FieldColumn::C1;
	constexpr auto position = domain::Position::FACE_DOWN_DEFENSE;
	constexpr dsl::EffectRef effect{.code = domain::CardCode{123}, .index = 0};

	const std::array<flow::PlayerAction, 8> candidates
	{
			flow::action::AdvancePhase{},
			flow::action::NormalSummon{.card = hand, .column = column, .tributes = {field}, .type = domain::NormalSummonType::SUMMON},
			flow::action::NormalSummon{.card = hand, .column = column, .tributes = {}, .type = domain::NormalSummonType::SET},
			flow::action::FlipSummon{field},
			flow::action::ChangePosition{.card = field, .position = position},
			flow::action::DeclareAttack{.attacker = field, .target = std::nullopt},
			flow::action::Activate{.card = hand, .effect = effect},
			flow::action::SetSpellTrap{.card = hand, .placement = domain::SpellTrapPlacement{.column = column, .position = position}},
	};
	constexpr flow::ActionId id{91, 4};
	for (const auto& candidate: candidates)
	{
		const auto wire = encode(Request{1, Start{id, candidate}}).value();
		const auto message = nlohmann::json::parse(wire);
		CHECK_FALSE(message.contains("index"));
		CHECK_FALSE(message.contains("catalog"));
		CHECK(message.at("action_id").size() == 2);
		const auto decoded = decode(wire);
		REQUIRE(decoded.has_value());
		const auto& start = std::get<Start>(std::get<Request>(*decoded).payload);
		CHECK(start.id == id);
		CHECK(start.action == candidate);
		CHECK(encode(*decoded).value() == wire);
		auto invalid = message;
		invalid["action"]["index"] = 0;
		CHECK_FALSE(decode(invalid.dump()));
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
			// 上限来自效果文本，允许超过当前实际可选张数。
			flow::PlayerDecisionView::CardSelectionDecision{.min = 1, .max = 3, .candidates = {hand, flow::PlayerDecisionView::DeckCard{effect.code}}},
			flow::PlayerDecisionView::FieldLocationDecision{.card = hand, .candidates = {field}},
			flow::PlayerDecisionView::MonsterPositionDecision{.card = hand, .candidates = {position}},
			Order{.optional = false, .candidates = {trigger}},
	};
	constexpr std::array kinds{"chain_response", "attack_replay", "card_selection", "field_location", "monster_position", "trigger_order"};
	for (index_type i = 0; i < decisions.size(); ++i)
	{
		service::PlayerUpdate current{};
		current.status = flow::SessionStatus::WAITING;
		current.view.viewer = first;
		current.view.initialized = true;
		current.pending = flow::PlayerDecisionView{{.session = 1, .sequence = 2}, first, decisions[i]};
		const auto wire = update(1, {3, current});
		const auto output = decode_output(wire);
		REQUIRE(output.has_value());
		const auto& received = std::get<Update>(*output);
		CHECK(received.kind == Update::Kind::UPDATE);
		CHECK(update(received.session, received.message) == wire);
		auto invalid = nlohmann::json::parse(wire);
		invalid["pending"]["player"] = "second";
		CHECK_FALSE(decode_output(invalid.dump()).has_value());
		invalid["pending"]["player"] = "first";
		invalid["pending"]["id"]["session"] = "2";
		CHECK_FALSE(decode_output(invalid.dump()).has_value());
		const auto encoded = nlohmann::json::parse(wire).at("pending");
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
			CHECK(encoded.at("max") == 3);
		}
		if (std::holds_alternative<Order>(decisions[i]))
		{
			CHECK(encoded.at("optional") == false);
			CHECK(encoded.at("candidates").front().at("event") == "damage_step_start");
		}
	}
}

TEST_CASE("network::protocol 从本席同步到完整上级召唤,手牌和共享格位按本轮位置提交")
{
	constexpr domain::CardCode low{70500001}, mixed{70500009};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{low, mixed}).value();
	flow::DuelConfig config{};
	config.decks[0].assign(10, low);
	config.decks[1].assign(10, low);
	service::MatchDriver driver{UINT64_MAX, cards, config};
	REQUIRE(driver.initialize().has_value());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& own = setup.state.player_boards[0].selection_order;
	const auto& other = setup.state.player_boards[1].selection_order;
	using Column = domain::FieldColumn;
	setup.state.cards.at(own[0]).placement = domain::MonsterPlacement{Column::C1, domain::Position::FACE_UP_ATTACK};
	setup.state.cards.at(own[1]).code = mixed;
	setup.state.cards.at(other[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, domain::Position::FACE_UP_ATTACK};
	const auto current = driver.restore(setup).value();
	const auto wire = update(UINT64_MAX, {2, current.first});
	const auto sync = synchronize(UINT64_MAX, {2, 2, driver.reconnect(first).value()});
	client::Session client{UINT64_MAX, first};
	for (const auto& text: {wire, sync})
	{
		const auto output = std::get<Update>(decode_output(text).value());
		CHECK(output.message.update.actions == current.first.actions);
		REQUIRE(client.apply(output.message.update));
	}
	const auto hidden = nlohmann::json::parse(update(UINT64_MAX, {2, current.second}));
	CHECK(hidden.at("actions").is_null());
	const auto message = nlohmann::json::parse(wire);
	const auto& context = message.at("actions");
	CHECK(context.size() == 7);
	CHECK(context.at("revision") == std::to_string(current.first.actions->id.revision));
	CHECK(context.at("normal_summons")[0][0].at("sources") == nlohmann::json::array({"field", "opponent_field"}));
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/status", "waiting"}, {"/view/viewer", "second"}, {"/actions", nullptr}, {"/actions/revision", "01"},
			     {"/actions/normal_summon_remaining", false}, {"/actions/normal_summons", nlohmann::json::array()},
			     {"/actions/normal_summons/0/0/tributes", 256}, {"/actions/normal_summons/0/0/sources/1", "field"},
			     {"/actions/normal_summons/0/0/sources/0", "hand"}})
	{
		CAPTURE(path);
		auto invalid = message;
		invalid.at(nlohmann::json::json_pointer{path}) = value;
		CHECK_FALSE(decode_output(invalid.dump()).has_value());
	}

	REQUIRE(client.begin_normal_summon({first, domain::Zone::HAND, {}, 0}, domain::NormalSummonType::SUMMON));
	REQUIRE(client.toggle_tribute({{}, domain::Zone::EXTRA_MONSTER, Column::EX1, {}}));
	REQUIRE(client.toggle_tribute({first, domain::Zone::MONSTER, Column::C1, {}}));
	REQUIRE(client.select_column(Column::C1));
	const auto choice = client.confirm().value();
	const auto text = encode(Request{7, Start{choice.id, choice.action}}).value();
	const auto start = std::get<Start>(std::get<Request>(decode(text).value()).payload);
	CHECK(start.action == choice.action);
	CHECK(driver.start(first, start.id, start.action).has_value());

	auto invalid = nlohmann::json::parse(text);
	invalid["index"] = 0;
	CHECK_FALSE(decode(invalid.dump()).has_value());
	invalid.erase("action");
	CHECK_FALSE(decode(invalid.dump()).has_value());
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/action/kind", "activate"}, {"/action/column", 5}, {"/action/card/index", 256},
			     {"/action/card/zone", "graveyard"}, {"/action/tributes/0/zone", "spell_trap"},
			     {"/action/tributes/0/player", "second"}, {"/action/tributes/0/column", 0}})
	{
		CAPTURE(path);
		invalid = nlohmann::json::parse(text);
		invalid[nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()).has_value());
	}
}

TEST_CASE("network::protocol 主动特召按定义提交路线,手牌选项和输入均限本席")
{
	constexpr domain::CardCode code{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, code);
	}
	service::MatchDriver driver{15, cards, config};
	REQUIRE(driver.initialize().has_value());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto seat = driver.restore(setup).value().first;
	// 同一张手牌有两种方式,菜单下标与脚本定义下标不同
	const auto hand = [](std::size_t index)
	{
		return flow::CardLocation{first, domain::Zone::HAND, {}, index};
	};
	seat.actions->special_summons = {
			{hand(2), dsl::EffectRef{code, 3}, false, {}},
			{hand(2), dsl::SummonProcedureRef{code, 0}, true, flow::SpecialSummonRouteView::HandSelection{1, 1, {hand(0), hand(4)}}},
	};
	const auto wire = update(15, {2, seat});
	REQUIRE(decode_output(wire).has_value());
	const auto output = std::get<Update>(decode_output(wire).value());
	CHECK(output.message.update.actions == seat.actions);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/index", 5}, {"/route/code", 70500002}, {"/route/kind", "other"}, {"/selection/min", 2},
			     {"/selection/candidates/1/index", 0}, {"/selection/candidates/1/index", 5}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(wire);
		invalid["actions"]["special_summons"][1].at(nlohmann::json::json_pointer{path}) = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}

	client::Session client{15, first};
	REQUIRE(client.apply(output.message.update));
	REQUIRE(client.special_summon_candidates().size() == 1);
	REQUIRE(client.begin_special_summon(client.special_summon_candidates().front()));
	CHECK_FALSE(client.special_summon_draft()->route);
	CHECK_FALSE(client.select_route(2));
	REQUIRE(client.select_route(0));
	REQUIRE(client.select_column(domain::FieldColumn::C1));
	CHECK_FALSE(client.select_position(domain::Position::FACE_UP_DEFENSE));
	REQUIRE(client.undo());
	REQUIRE(client.undo());
	CHECK_FALSE(client.special_summon_draft()->route);
	REQUIRE(client.select_route(1));
	REQUIRE(client.toggle_input({first, domain::Zone::HAND, {}, 4}));
	REQUIRE(client.select_column(domain::FieldColumn::C2));
	REQUIRE(client.select_position(domain::Position::FACE_UP_DEFENSE));
	const auto choice = client.confirm().value();
	const auto text = encode(Request{8, Start{choice.id, choice.action}}).value();
	const auto start = std::get<Start>(std::get<Request>(decode(text).value()).payload);
	CHECK(start.action == choice.action);
	const auto message = nlohmann::json::parse(text);
	const auto& special = message.at("action");
	CHECK(special.at("route").at("kind") == "rule");
	CHECK(special.at("route").at("index") == 0);
	CHECK_FALSE(decode(R"({"version":14,"type":"expand","request_id":"8","action":"special_summon"})"));
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/index", 256}, {"/card/zone", "graveyard"}, {"/route/kind", "unknown"}, {"/route/index", -1},
			     {"/inputs/0/0/player", "second"}, {"/inputs/0/1", special.at("inputs")[0][0]}, {"/inputs/1", nlohmann::json::array()},
			     {"/player", "opponent"}, {"/placement/zone", "extra_monster"}, {"/placement/column", 5},
			     {"/placement/position", "face_down_defense"}, {"/index", 0}})
	{
		CAPTURE(path);
		auto invalid = message;
		invalid["action"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()));
	}
}

TEST_CASE("network::protocol Synchro 同列主区和共享格分开传送,拒绝混合参数")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode star{44508094}, tuner{87979586}, other{43096270};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, tuner, other}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, other);
	}
	config.extra_decks[0] = {star};
	service::MatchDriver driver{16, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& own = setup.state.player_boards[0].selection_order;
	auto& instances = setup.state.cards;
	auto hand = own;
	std::erase_if(
		hand,
		[&](const auto handle)
		{
			return domain::zone_of(instances.at(handle).placement) != Zone::HAND;
		}
	);
	instances.at(hand.at(0)).code = tuner;
	instances.at(hand.at(0)).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(hand.at(1)).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	const auto seats = driver.restore(setup).value();
	CHECK(update(16, {2, seats.second}).find("44508094") == std::string::npos);
	const auto wire = update(16, {2, seats.first});
	const auto decoded = decode_output(wire);
	REQUIRE(decoded);
	const auto& seat = std::get<Update>(*decoded).message.update;
	CHECK(seat.actions == seats.first.actions);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/player", "second"}, {"/card/index", 1}, {"/route/kind", "effect"}, {"/synchro/min", 0},
			     {"/synchro/max", 0}, {"/synchro/level", 0}, {"/synchro/candidates/0/level", 0}, {"/synchro/candidates/0/tuner", 0},
			     {"/synchro/candidates/1/column", 4}, {"/synchro/candidates/0/zone", "graveyard"}, {"/selection", nullptr}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(wire);
		invalid["actions"]["special_summons"][0][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}

	client::Session actor{16, first};
	REQUIRE(actor.apply(seat));
	REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 0}));
	REQUIRE(actor.toggle_input({{}, Zone::EXTRA_MONSTER, Column::EX1, {}}));
	REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C2, {}}));
	REQUIRE(actor.select_destination(domain::ExtraMonsterLocation{Column::EX1}));
	REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
	const auto choice = actor.confirm().value();
	const auto text = encode(Request{8, Start{choice.id, choice.action}}).value();
	const auto request = decode(text);
	REQUIRE(request);
	const auto& start = std::get<Start>(std::get<Request>(*request).payload);
	CHECK(start.action == choice.action);
	const auto message = nlohmann::json::parse(text);
	const auto& selection = message.at("action").at("synchro");
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/zone", "hand"}, {"/inputs", nlohmann::json::array()}, {"/synchro/tuner/player", "first"},
			     {"/synchro/non_tuners/0", selection.at("tuner")}, {"/synchro/non_tuners/1", selection.at("non_tuners")[0]},
			     {"/synchro/non_tuners/0/player", "second"}, {"/synchro/non_tuners", nlohmann::json::array()},
			     {"/placement/position", "face_down_defense"}, {"/placement/column", 0}, {"/synchro/level", 8}})
	{
		CAPTURE(path);
		auto invalid = message;
		invalid["action"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()));
	}
	REQUIRE(driver.start(first, choice.id, start.action));
}

TEST_CASE("network::protocol 对手抽卡只提供诱发摘要,替换抽到的卡不改变整条消息")
{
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
		const auto action = driver.reconnect(first).value().actions.value();
		const auto placement = driver.start(first, action.id, action.activations.at(0)).value();
		const auto result = driver.reply(first, placement.first.pending.value()->id, {0}).value();
		CHECK_FALSE(result.first.pending.value().has_value());
		const auto wire = update(9, {1, result.second});
		const auto output = decode_output(wire);
		REQUIRE(output.has_value());
		const auto& received = std::get<Update>(*output);
		CHECK(update(received.session, received.message) == wire);
		const auto message = nlohmann::json::parse(wire);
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
		initial.first.status = flow::SessionStatus::WAITING;
		initial.first.actions.reset();
		initial.first.pending = std::unexpected{domain::RejectReason::UNSUPPORTED_DECISION_VIEW};
		const auto left = nlohmann::json::parse(update(1, {1, initial.first}));
		const auto right = nlohmann::json::parse(update(1, {1, initial.second}));
		CHECK(left.at("pending_error") == "unsupported_decision_view");
		const auto received = decode_output(left.dump());
		REQUIRE(received.has_value());
		const auto& pending = std::get<Update>(*received).message.update.pending;
		REQUIRE_FALSE(pending.has_value());
		CHECK(pending.error() == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		CHECK_FALSE(right.contains("pending_error"));
		CHECK(right.dump().find(std::to_string(std::to_underlying(hidden))) != std::string::npos);
		return left;
	};
	CHECK(opening(reveal) == opening(broken));
}

TEST_CASE("network::protocol 客户端请求与服务端解析共享精确编号和下标范围")
{
	const std::array<Input, 4> inputs
	{
			Bind{UINT64_MAX, "seat"},
			Acknowledge{UINT64_MAX},
			Request{42, Start{{1, UINT64_MAX}, flow::action::AdvancePhase{domain::Phase::END}}},
			Request{3, Reply{{1, 2}, {3, 1, 0}}},
	};
	for (const auto& input: inputs)
	{
		const auto wire = encode(input);
		REQUIRE(wire.has_value());
		const auto received = decode(*wire);
		REQUIRE(received.has_value());
		CHECK(encode(*received) == wire);
	}
	CHECK_FALSE(encode(Bind{1, ""}).has_value());
	CHECK_FALSE(encode(Bind{1, std::string(max_ticket_bytes + 1, 'x')}).has_value());
	if constexpr (sizeof(index_type) > sizeof(std::uint32_t))
	{
		CHECK_FALSE(encode(Request{1, Reply{{1, 2}, {SIZE_MAX}}}).has_value());
	}
}

TEST_CASE("network::protocol 取除题只指向当前宿主,同名素材按公开次序显示")
{
	constexpr auto column = domain::FieldColumn::EX2;
	const flow::CardLocation host{std::nullopt, domain::Zone::EXTRA_MONSTER, column, std::nullopt};
	const flow::PlayerView::Card card{first, second, domain::CardCode{10443957}, column, domain::Position::FACE_UP_ATTACK};
	service::PlayerUpdate current{};
	current.status = flow::SessionStatus::WAITING;
	current.view.initialized = true;
	current.view.viewer = second;
	current.view.field.push_back({std::nullopt, domain::Zone::EXTRA_MONSTER, column, card});
	auto& slot = current.view.field.back();
	slot.overlays = {{domain::CardCode{70095154}, first}, {domain::CardCode{70095154}, second}};
	using Selection = flow::PlayerDecisionView::OverlaySelectionDecision;
	current.pending = flow::PlayerDecisionView{{.session = 1, .sequence = 2}, second, Selection{host}};
	const auto wire = update(1, {3, current});
	const auto output = decode_output(wire);
	REQUIRE(output);
	CHECK(update(1, std::get<Update>(*output).message) == wire);
	const auto encoded = nlohmann::json::parse(wire).at("pending");
	CHECK(encoded.at("kind") == "overlay_selection");
	CHECK_FALSE(encoded.contains("candidates"));
	CHECK(Selection{host}.candidates_for(current.view).size() == 2);

	SUBCASE("没有宿主")
	{
		slot.card.reset();
		slot.overlays.clear();
	}
	SUBCASE("宿主未持有素材")
	{
		slot.overlays.clear();
	}
	SUBCASE("不属于答题者")
	{
		slot.card->controller = first;
	}
	SUBCASE("位置不匹配")
	{
		std::get<Selection>((*current.pending)->payload).host.column = domain::FieldColumn::EX1;
	}
	CHECK_FALSE(decode_output(update(1, {3, current})));
	client::Session actor{1, second};
	CHECK_FALSE(actor.apply(current));
}

TEST_CASE("network::protocol 绑定同步、场格列与单席展示")
{
	service::PlayerUpdate current{};
	current.status = flow::SessionStatus::FINISHED;
	current.view.initialized = true;
	current.view.viewer = second;
	current.view.life_points = {0, 0};
	current.view.outcome = flow::Outcome{std::nullopt, domain::WinReason::LIFE_POINTS};
	constexpr auto column = domain::FieldColumn::EX1;
	const flow::PlayerView::Card card{first, second, domain::CardCode{123}, column, domain::Position::FACE_UP_ATTACK};
	current.view.field.push_back({std::nullopt, domain::Zone::EXTRA_MONSTER, column, card});
	current.view.disclosures.push_back({utility::EnumMask{first, second}, {domain::CardCode{321}, domain::CardCode{123}}});
	const service::PlayerSynchronization state{7, UINT64_MAX, current};
	const auto binding = std::get<Bound>(decode_output(bound(9, second, state)).value());
	CHECK(binding.player == second);
	CHECK(binding.acknowledged == 7);
	CHECK(binding.sequence == UINT64_MAX);
	const auto wire = synchronize(9, state);
	const auto output = decode_output(wire);
	REQUIRE(output.has_value());
	const auto& sync = std::get<Update>(*output);
	CHECK(sync.kind == Update::Kind::SYNC);
	CHECK(sync.message.sequence == UINT64_MAX);
	const auto& view = sync.message.update.view;
	CHECK(view.initialized);
	REQUIRE(view.outcome.has_value());
	CHECK(view.outcome->is_draw());
	REQUIRE(view.field.front().card.has_value());
	CHECK(view.field.front().card->column == column);
	CHECK(view.disclosures.front().viewers.contains(second));
	CHECK_FALSE(view.disclosures.front().viewers.contains(first));
	CHECK(synchronize(9, {7, sync.message.sequence, sync.message.update}) == wire);
	auto invalid = nlohmann::json::parse(wire);
	invalid["view"]["field"][0]["column"] = 257;
	CHECK_FALSE(decode_output(invalid.dump()).has_value());
	invalid["view"]["field"][0]["column"] = 0;
	CHECK_FALSE(decode_output(invalid.dump()).has_value());
}

TEST_CASE("network::protocol 客户端区分成功、拒绝与连接关闭")
{
	CHECK(std::get<Result>(decode_output(result(1, {})).value()).outcome.has_value());
	const std::array<service::PlayerError, 3> errors{service::Disconnected{}, service::DeliveryError::QUEUE_FULL, domain::RejectReason::INVALID_TARGET};
	for (const auto& reason: errors)
	{
		const auto wire = result(UINT64_MAX, std::unexpected{reason});
		const auto response = std::get<Result>(decode_output(wire).value());
		REQUIRE_FALSE(response.outcome.has_value());
		CHECK(result(response.request, response.outcome) == wire);
	}
	CHECK(std::get<Error>(decode_output(error("invalid_binding")).value()).reason == "invalid_binding");
	CHECK(std::holds_alternative<Closed>(decode_output(closed()).value()));
	for (const auto text:
	     {
			     R"({"version":14,"type":"closed","type":"closed"})",
			     R"({"version":14,"type":"result","request_id":"1","accepted":true,"reason":"wrong_phase"})",
			     R"({"version":14,"type":"result","request_id":"1","accepted":false,"reason":"unknown"})",
			     R"({"version":14,"type":"options","request_id":"01","options":null})",
			     R"({"version":14,"type":"bound","player":"first","session":"1","seq":"2","acknowledged":"3"})",
			     R"({"version":14,"type":"bind","session":"1","ticket":"seat"})",
	     }
	)
	{
		CAPTURE(text);
		CHECK_FALSE(decode_output(text).has_value());
	}
}

TEST_CASE("network::protocol Formula 待答同步与重连,校验本席素材和完整落点")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode star{44508094}, formula{50091196}, skull{70781052};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, skull);
	}
	config.extra_decks[1] = {star, star};
	service::MatchDriver driver{17, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto hand = setup.state.player_boards[1].selection_order;
	auto& instances = setup.state.cards;
	std::erase_if(
		hand,
		[&](const auto handle)
		{
			return domain::zone_of(instances.at(handle).placement) != Zone::HAND;
		}
	);
	instances.at(hand.at(0)).code = formula;
	instances.at(hand.at(0)).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(hand.at(1)).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	const auto opening = driver.restore(setup).value();
	auto seats = driver.start(first, opening.first.actions->id, flow::action::AdvancePhase{domain::Phase::END}).value();
	const auto answer = [&](indices_type indices)
	{
		seats = driver.reply(second, seats.second.pending.value()->id, std::move(indices)).value();
	};
	answer({0});
	answer({1});
	CHECK(update(17, {3, seats.first}).find("44508094") == std::string::npos);
	REQUIRE_FALSE(seats.first.pending.value());
	const auto wire = update(17, {3, driver.reconnect(second).value()});
	const auto output = decode_output(wire);
	REQUIRE(output);
	const auto& received = std::get<Update>(*output);
	CHECK(update(received.session, received.message) == wire);
	client::Session actor{17, second};
	REQUIRE(actor.apply(received.message.update));
	const auto* question = actor.synchro_material_question();
	REQUIRE(question);
	CHECK(question->card.index == 1);
	CHECK(actor.materials() == indices_type{question->selection.required});
	CHECK_FALSE(actor.toggle_material(question->selection.required));
	CHECK_FALSE(actor.toggle_material(42));
	const auto other = actor.material_choices().at(0);
	REQUIRE(actor.toggle_material(other));
	CHECK(actor.materials_complete());
	REQUIRE(actor.apply(driver.reconnect(second).value()));
	CHECK_FALSE(actor.materials_complete());
	REQUIRE(actor.toggle_material(other));
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/player", "first"}, {"/card/index", 2}, {"/required", 2}, {"/required", -1},
			     {"/synchro/candidates/0/level", 0}, {"/synchro/candidates/1/column", 3},
			     {"/main", nlohmann::json::array()}, {"/main", {1, 1}}, {"/own_extra", {1, 1}}, {"/own_extra", {0}}, {"/other_extra", {1}}, {"/unknown", true}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(wire);
		invalid["pending"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	answer(actor.materials());
	answer({6});
	const auto position = update(17, {5, driver.reconnect(second).value()});
	REQUIRE(decode_output(position));
	auto message = nlohmann::json::parse(position);
	CHECK_FALSE(message["pending"].contains("location"));
	message["pending"]["location"] = {{"zone", "monster"}, {"column", 3}, {"player", "first"}};
	CHECK_FALSE(decode_output(message.dump()));
	answer({1});
	CHECK(driver.snapshot().has_value());
}

TEST_CASE("network::protocol Xyz 奇妙超量的手续与素材分开作答,重连保留已选手续")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode infinity{10443957}, nova{58069384}, wonder{73860462}, ufo{7602840};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, wonder, ufo}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, ufo);
	}
	config.extra_decks[1] = {infinity, infinity};
	service::MatchDriver driver{17, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto hand = setup.state.player_boards[1].selection_order;
	auto& instances = setup.state.cards;
	std::erase_if(
		hand,
		[&](const auto handle)
		{
			return domain::zone_of(instances.at(handle).placement) != Zone::HAND;
		}
	);
	instances.at(hand.at(0)).code = wonder;
	instances.at(hand.at(0)).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	instances.at(hand.at(1)).code = nova;
	for (auto i = 1uz; i < 5; ++i)
	{
		instances.at(hand.at(i)).placement = domain::MonsterPlacement{domain::field_columns[i - 1], Position::FACE_UP_ATTACK};
	}
	const auto opening = driver.restore(setup).value();
	auto seats = driver.start(first, opening.first.actions->id, flow::action::AdvancePhase{domain::Phase::END}).value();
	const auto answer = [&](indices_type indices)
	{
		seats = driver.reply(second, seats.second.pending.value()->id, std::move(indices)).value();
	};
	answer({0});
	answer({1});
	client::Session actor{17, second};
	const auto sync = [&]()
	{
		CHECK(update(17, {3, seats.first}).find("10443957") == std::string::npos);
		CHECK_FALSE(seats.first.pending.value());
		const auto wire = update(17, {3, driver.reconnect(second).value()});
		const auto output = decode_output(wire);
		REQUIRE(output);
		const auto& received = std::get<Update>(*output);
		CHECK(update(received.session, received.message) == wire);
		REQUIRE(actor.apply(received.message.update));
		return nlohmann::json::parse(wire);
	};
	const auto routes = sync();
	const auto& question = routes.at("pending");
	CHECK(question.at("kind") == "xyz_procedure");
	CHECK(question.at("card").at("index") == 1);
	REQUIRE(question.at("candidates").size() == 2);
	CHECK(question.at("candidates")[0].at("count") == 3);
	CHECK(question.at("candidates")[1].at("overlay") == true);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/player", "first"}, {"/card/index", 2}, {"/candidates/0/count", 4}, {"/candidates/1/count", 2},
			     {"/candidates/0/candidates/0/zone", "graveyard"}, {"/candidates", {question.at("candidates")[0]}}, {"/unknown", 1}})
	{
		CAPTURE(path);
		auto invalid = routes;
		invalid["pending"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	answer({0});
	const auto materials = sync();
	CHECK(materials.at("pending").at("kind") == "xyz_material");
	CHECK(materials.at("pending").at("xyz") == question.at("candidates")[0]);
	REQUIRE(actor.xyz_material_question());
	CHECK(actor.materials().empty());
	CHECK_FALSE(actor.toggle_material(3));
	REQUIRE(actor.toggle_material(1));
	CHECK_FALSE(actor.materials_complete());
	CHECK(actor.material_choices() == indices_type{0, 2});
	REQUIRE(actor.apply(driver.reconnect(second).value()));
	REQUIRE(actor.xyz_material_question());
	CHECK(actor.materials().empty());
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/player", "first"}, {"/required", 1}, {"/xyz/count", 0}, {"/xyz/overlay", true},
			     {"/xyz/candidates/0", question.at("candidates")[0].at("candidates")[1]}, {"/xyz/unknown", false}})
	{
		CAPTURE(path);
		auto invalid = materials;
		invalid["pending"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	for (auto i: {2uz, 0uz, 1uz})
	{
		REQUIRE(actor.toggle_material(i));
	}
	CHECK(actor.materials_complete());
	CHECK(actor.material_choices().empty());
	answer(actor.materials());
	CHECK(sync().at("pending").at("kind") == "field_location");
	answer({0});
	CHECK(sync().at("pending").at("kind") == "monster_position");
	answer({0});
	REQUIRE(driver.snapshot());
	CHECK(update(17, {4, seats.first}).find("10443957") != std::string::npos);
}

TEST_CASE("network::protocol Link 选材复用公开箭头,成组后可加选、撤销和重连")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode decode{1861629}, ip{65741786}, ufo{7602840};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, ip, ufo}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, ufo);
	}
	config.extra_decks[1] = {decode, decode};
	service::MatchDriver driver{17, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto hand = setup.state.player_boards[1].selection_order;
	auto& instances = setup.state.cards;
	std::erase_if(
		hand,
		[&](const auto handle)
		{
			return domain::zone_of(instances.at(handle).placement) != Zone::HAND;
		}
	);
	instances.at(hand.at(0)).code = ip;
	instances.at(hand.at(0)).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(hand.at(1)).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	instances.at(hand.at(2)).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
	const auto opening = driver.restore(setup).value();
	auto seats = driver.start(first, opening.first.actions->id, flow::action::AdvancePhase{domain::Phase::END}).value();
	const auto answer = [&](indices_type indices)
	{
		seats = driver.reply(second, seats.second.pending.value()->id, std::move(indices)).value();
	};
	answer({0});
	answer({1});
	CHECK(update(17, {3, seats.first}).find("1861629") == std::string::npos);
	REQUIRE_FALSE(seats.first.pending.value());
	const auto wire = update(17, {3, driver.reconnect(second).value()});
	const auto output = decode_output(wire);
	REQUIRE(output);
	const auto& received = std::get<Update>(*output);
	CHECK(update(received.session, received.message) == wire);
	client::Session actor{17, second};
	REQUIRE(actor.apply(received.message.update));
	const auto* question = actor.link_material_question();
	REQUIRE(question);
	CHECK(question->card.index == 1);
	CHECK(actor.materials() == indices_type{question->selection.required});
	CHECK_FALSE(actor.toggle_material(question->selection.required));
	CHECK_FALSE(actor.toggle_material(42));
	const auto options = actor.material_choices();
	REQUIRE(options.size() == 2);
	REQUIRE(actor.toggle_material(options[0]));
	CHECK(actor.materials_complete());
	CHECK(actor.material_choices() == indices_type{options[1]});
	REQUIRE(actor.toggle_material(options[1]));
	CHECK(actor.materials_complete());
	CHECK(actor.material_choices().empty());
	REQUIRE(actor.toggle_material(options[0]));
	CHECK(actor.materials_complete());
	REQUIRE(actor.apply(driver.reconnect(second).value()));
	CHECK_FALSE(actor.materials_complete());
	CHECK(actor.materials().size() == 1);
	CHECK_FALSE(nlohmann::json::parse(wire).at("pending").contains("field"));
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/card/player", "first"}, {"/card/index", 2}, {"/required", 3}, {"/required", -1},
			     {"/link/min", 0}, {"/link/max", 4}, {"/link/target", {"top", "top"}},
			     {"/link/candidates/0/column", 4}, {"/link/candidates/1", {{"zone", "monster"}, {"column", 1}}},
			     {"/link/unknown", 1}, {"/unknown", true}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(wire);
		invalid["pending"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	REQUIRE(actor.toggle_material(options[1]));
	REQUIRE(actor.toggle_material(options[0]));
	answer(actor.materials());
	const auto location = update(17, {4, seats.second});
	REQUIRE(decode_output(location));
	CHECK(nlohmann::json::parse(location).at("pending").at("kind") == "field_location");
	answer({0});
	CHECK(driver.snapshot().has_value());
}

TEST_CASE("network::protocol Xyz 公开素材归属,不泄露里侧宿主,拒绝非法格位及混合参数")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode nova{58069384}, infinity{10443957}, machine{7602840};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{nova, infinity, machine}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, machine);
	}
	config.extra_decks[0] = {infinity};
	service::MatchDriver driver{92, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto& own = setup.state.player_boards[0].selection_order;
	auto& instances = setup.state.cards;
	const auto host = *std::ranges::find_if(
		own,
		[&](const auto handle)
		{
			return domain::zone_of(instances.at(handle).placement) == Zone::HAND;
		}
	);
	auto& monster = instances.at(host);
	monster.code = nova;
	monster.placement = domain::MonsterPlacement{Column::C3, Position::FACE_DOWN_DEFENSE};
	auto& other = setup.state.player_boards[1].selection_order;
	const auto material = other.back();
	other.pop_back();
	instances.at(material).placement = domain::OverlayPlacement{};
	monster.overlays = {material};
	const auto hidden = driver.restore(setup).value();
	const auto wire = update(92, {2, hidden.second});
	CHECK(wire.find("58069384") == std::string::npos);
	CHECK(wire.find("10443957") == std::string::npos);
	const auto decoded = decode_output(wire);
	REQUIRE(decoded);
	const auto& view = std::get<Update>(*decoded).message.update.view;
	const auto slot = std::ranges::find_if(
		view.field,
		[](const auto& entry)
		{
			return !entry.overlays.empty();
		}
	);
	REQUIRE(slot != view.field.end());
	CHECK_FALSE(slot->card->code);
	CHECK(slot->overlays == std::vector<flow::PlayerView::Overlay>{{machine, second}});
	monster.placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
	const auto seats = driver.restore(setup).value();
	const auto active = update(92, {3, seats.first});
	REQUIRE(decode_output(active));
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/xyz/count", 2}, {"/xyz/candidates/0/column", 4}, {"/xyz/candidates/0/zone", "hand"},
			     {"/xyz/candidates/1", {{"zone", "monster"}, {"column", 2}}}, {"/selection", nullptr}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(active);
		invalid["actions"]["special_summons"][1][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}

	client::Session actor{92, first};
	REQUIRE(actor.apply(seats.first));
	REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 0}));
	REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C3, {}}));
	REQUIRE(actor.select_destination(domain::MonsterLocation{Column::C3}));
	REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
	const auto choice = actor.confirm().value();
	const auto text = encode(Request{5, Start{choice.id, choice.action}}).value();
	REQUIRE(decode(text));
	CHECK(std::get<Start>(std::get<Request>(decode(text).value()).payload).action == choice.action);
	const auto message = nlohmann::json::parse(text);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/xyz/1", message.at("action").at("xyz")[0]}, {"/xyz/0/player", "second"}, {"/xyz/0/zone", "overlay"},
			     {"/xyz", nlohmann::json::array()}, {"/inputs", nlohmann::json::array()}, {"/synchro", nullptr}})
	{
		CAPTURE(path);
		auto invalid = message;
		invalid["action"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()));
	}
}

TEST_CASE("network::protocol Link 两席只共享场上箭头,拒绝伪造的范围、候选和参数")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	constexpr domain::CardCode decode_card{1861629}, talker{53413628}, machine{7602840};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode_card, talker, machine}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, machine);
	}
	config.extra_decks[0] = {decode_card};
	service::MatchDriver driver{93, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto& instances = setup.state.cards;
	flow::handles_type hand;
	for (const auto handle: setup.state.player_boards[0].selection_order)
	{
		if (domain::zone_of(instances.at(handle).placement) == Zone::HAND)
		{
			hand.push_back(handle);
		}
	}
	instances.at(hand[0]).code = talker;
	instances.at(hand[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(hand[1]).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
	const auto seats = driver.restore(setup).value();
	const auto waiting = update(93, {2, seats.second});
	CHECK(waiting.find("1861629") == std::string::npos);
	CHECK(waiting.find("special_summons") == std::string::npos);
	const auto decoded = decode_output(waiting);
	REQUIRE(decoded);
	const auto& view = std::get<Update>(*decoded).message.update.view;
	const auto slot = std::ranges::find_if(

		view.field,
		[](const auto& entry)
		{
			return !entry.link_marker.empty();
		});
	REQUIRE(slot != view.field.end());
	CHECK(slot->link_marker == utility::EnumMask{domain::LinkMarker::TOP, domain::LinkMarker::BOTTOM});
	const auto active = update(93, {2, seats.first});
	const auto received = decode_output(active);
	REQUIRE(received);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/link/min", 0}, {"/link/max", 4}, {"/link/target", {"top", "top"}}, {"/link/target", {"unknown"}},
			     {"/link/candidates/0/zone", "hand"}, {"/link/candidates/1", {{"zone", "monster"}, {"column", 2}}},
			     {"/allow_defense", true}, {"/xyz", nullptr}})
	{
		CAPTURE(path);
		auto invalid = nlohmann::json::parse(active);
		invalid["actions"]["special_summons"][0][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/link_marker", {"left", "left"}}, {"/link_marker", nlohmann::json::array()}, {"/link_marker", {"unknown"}},
			     {"/card/position", "face_down_defense"}, {"/card/position", "face_up_defense"}, {"/card", nullptr}})
	{
		auto invalid = nlohmann::json::parse(waiting);
		invalid["view"]["field"][slot - view.field.begin()][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode_output(invalid.dump()));
	}
	client::Session actor{93, first};
	REQUIRE(actor.apply(std::get<Update>(*received).message.update));
	REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 0}));
	REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C3, {}}));
	REQUIRE(actor.toggle_input({{}, Zone::EXTRA_MONSTER, Column::EX1, {}}));
	REQUIRE(actor.select_destination(domain::ExtraMonsterLocation{Column::EX1}));
	CHECK_FALSE(actor.select_position(Position::FACE_UP_DEFENSE));
	const auto choice = actor.confirm().value();
	CHECK_FALSE(actor.confirm());
	const auto text = encode(Request{5, Start{choice.id, choice.action}}).value();
	REQUIRE(decode(text));
	CHECK(std::get<Start>(std::get<Request>(decode(text).value()).payload).action == choice.action);
	const auto message = nlohmann::json::parse(text);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/link/1", message.at("action").at("link")[0]}, {"/link/0/player", "second"}, {"/link/0/zone", "overlay"},
			     {"/link", nlohmann::json::array()}, {"/placement/position", "face_up_defense"}, {"/inputs", nullptr}, {"/xyz", nullptr}})
	{
		auto invalid = message;
		invalid["action"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()));
	}
	CHECK_FALSE(driver.start(second, choice.id, choice.action));
	auto bad = std::get<flow::action::SpecialSummon>(choice.action);
	bad.placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	const auto rejected = driver.start(first, choice.id, bad);
	REQUIRE_FALSE(rejected);
	REQUIRE(actor.resolve(choice.request, std::unexpected{service::PlayerError{rejected.error().reason}}));
	REQUIRE(actor.select_destination(domain::ExtraMonsterLocation{Column::EX2}));
	const auto retry = actor.confirm().value();
	REQUIRE(driver.start(first, retry.id, retry.action));
	CHECK_FALSE(driver.start(first, choice.id, choice.action));
}
