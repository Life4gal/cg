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

TEST_CASE("network::protocol v5 精确解析编号,拒绝额外字段和越界输入")
{
	const auto answer = decode(R"({"version":5,"type":"reply","request_id":"18446744073709551615","decision":{"session":"9007199254740993","sequence":"1"},"indices":[2,0]})");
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
			     R"({"version":4,"type":"ack","seq":"1"})",
			     R"({"version":5,"type":"ack","seq":"1","player":"first"})",
			     R"({"version":5,"type":"ack","seq":"1","seq":"2"})",
			     R"({"version":5,"type":"ack","seq":"18446744073709551616"})",
			     R"({"version":5,"type":"ack","seq":1})",
			     R"({"version":5,"type":"expand","request_id":"2","action":"unknown"})",
			     R"({"version":5,"type":"start","request_id":"1","catalog":{"session":"1","revision":"01","action":"activate"},"index":0})",
			     R"({"version":5,"type":"start","request_id":"1","catalog":{"session":"1","revision":"1","action":"activate","extra":0},"index":0})",
			     R"({"version":5,"type":"reply","request_id":"1","decision":{"session":"3","sequence":2},"indices":[]})",
			     R"({"version":5,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2","extra":0},"indices":[]})",
			     R"({"version":5,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[-1]})",
			     R"({"version":5,"type":"reply","request_id":"1","decision":{"session":"3","sequence":"2"},"indices":[1.5]})",
			     R"({"version":5,"type":"bind","session":"1","ticket":""})",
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
	constexpr auto actions = magic_enum::enum_values<flow::CatalogAction>();
	static_assert(actions.size() == candidates.size());
	for (index_type i = 0; i < candidates.size(); ++i)
	{
		const flow::PlayerActionView view{.id = {.session = 91, .revision = 4, .action = actions[i]}, .player = first, .candidates = {candidates[i]}};
		const auto wire = options(1, view);
		const auto output = decode_output(wire);
		REQUIRE(output.has_value());
		CHECK(std::get<Options>(*output).view == view);
		const auto response = nlohmann::json::parse(wire);
		CHECK(response.at("version") == 5);
		const auto& encoded = response.at("options");
		CHECK(encoded.at("candidates").size() == 1);
		nlohmann::json input{{"version", 5}, {"type", "start"}, {"request_id", "1"}, {"catalog", encoded.at("id")}};
		if (std::holds_alternative<flow::PlayerActionView::Summon>(candidates[i]))
		{
			input["summon"] = encoded.at("candidates").front();
			auto invalid = response;
			invalid["options"]["player"] = "second";
			CHECK_FALSE(decode_output(invalid.dump()).has_value());
			invalid["options"]["candidates"][0]["column"] = 5;
			CHECK_FALSE(decode_output(invalid.dump()).has_value());
		}
		else
		{
			input["index"] = 0;
		}
		const auto decoded = decode(input.dump());
		REQUIRE(decoded.has_value());
		CHECK(std::get<Start>(std::get<Request>(*decoded).payload).catalog == view.id);
		CHECK(nlohmann::json::parse(encode(*decoded).value()) == input);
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
	CHECK(context.size() == 3);
	CHECK(context.at("revision") == std::to_string(current.first.actions->revision));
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

	REQUIRE(client.begin_summon({first, domain::Zone::HAND, {}, 0}, domain::NormalSummonType::SUMMON));
	REQUIRE(client.toggle_tribute({{}, domain::Zone::EXTRA_MONSTER, Column::EX1, {}}));
	REQUIRE(client.toggle_tribute({first, domain::Zone::MONSTER, Column::C1, {}}));
	REQUIRE(client.select_column(Column::C1));
	const auto choice = client.confirm().value();
	const auto text = encode(Request{7, Start{choice.catalog, choice.summon}}).value();
	const auto start = std::get<Start>(std::get<Request>(decode(text).value()).payload);
	CHECK(std::get<flow::PlayerActionView::Summon>(start.input) == choice.summon);
	CHECK(driver.start(first, start.catalog, start.input).has_value());

	CHECK_FALSE(encode(Request{7, Start{choice.catalog, std::size_t{0}}}).has_value());
	auto invalid = nlohmann::json::parse(text);
	invalid["index"] = 0;
	CHECK_FALSE(decode(invalid.dump()).has_value());
	invalid.erase("summon");
	CHECK_FALSE(decode(invalid.dump()).has_value());
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/catalog/action", "activate"}, {"/summon/column", 5}, {"/summon/card/index", 256},
			     {"/summon/card/zone", "graveyard"}, {"/summon/tributes/0/zone", "spell_trap"},
			     {"/summon/tributes/1/player", "second"}, {"/summon/tributes/1/column", 0}})
	{
		CAPTURE(path);
		invalid = nlohmann::json::parse(text);
		invalid[nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(decode(invalid.dump()).has_value());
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
		const auto placement = driver.start(first, action.id, std::size_t{0}).value();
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
	const std::array<Input, 5> inputs
	{
			Bind{UINT64_MAX, "seat"},
			Acknowledge{UINT64_MAX},
			Request{UINT64_MAX, Expand{flow::CatalogAction::SET_SUMMON}},
			Request{42, Start{{1, UINT64_MAX, flow::CatalogAction::ADVANCE_PHASE}, UINT32_MAX}},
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
	CHECK_FALSE(encode(Request{1, Expand{static_cast<flow::CatalogAction>(255)}}).has_value());
	if constexpr (sizeof(index_type) > sizeof(std::uint32_t))
	{
		CHECK_FALSE(encode(Request{1, Reply{{1, 2}, {SIZE_MAX}}}).has_value());
	}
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

TEST_CASE("network::protocol 客户端区分成功、拒绝、空目录与连接关闭")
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
	CHECK_FALSE(std::get<Options>(decode_output(options(1, std::nullopt)).value()).view.has_value());
	CHECK(std::get<Error>(decode_output(error("invalid_binding")).value()).reason == "invalid_binding");
	CHECK(std::holds_alternative<Closed>(decode_output(closed()).value()));
	for (const auto text:
	     {
			     R"({"version":5,"type":"closed","type":"closed"})",
			     R"({"version":5,"type":"result","request_id":"1","accepted":true,"reason":"wrong_phase"})",
			     R"({"version":5,"type":"result","request_id":"1","accepted":false,"reason":"unknown"})",
			     R"({"version":5,"type":"options","request_id":"01","options":null})",
			     R"({"version":5,"type":"bound","player":"first","session":"1","seq":"2","acknowledged":"3"})",
			     R"({"version":5,"type":"bind","session":"1","ticket":"seat"})",
	     }
	)
	{
		CAPTURE(text);
		CHECK_FALSE(decode_output(text).has_value());
	}
}
