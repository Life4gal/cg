#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/effect.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/content/card_reader_json.hpp>
#include <cg/content/state_registry.hpp>
#include <cg/content/card_library.hpp>
#include <cg/content/types.hpp>

#include "support.hpp"

#include <nlohmann/json.hpp>
#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using namespace cg::test;

	const content::Environment inline_environment{};
	std::mt19937_64 g_random{123456789};

	[[nodiscard]] constexpr auto raigeki_card_code() noexcept -> domain::CardCode
	{
		return domain::CardCode{12580477};
	}

	[[nodiscard]] auto read_card_script(const std::string_view file) -> std::optional<dsl::CardScript>
	{
		const std::ifstream stream{std::filesystem::path{CG_CARDS_NEW_DIR} / file, std::ios::binary};
		if (!stream.good())
		{
			return std::nullopt;
		}

		std::stringstream buffer{};
		buffer << stream.rdbuf();

		content::CardReaderJson reader{inline_environment.vocabulary};
		return reader.read_card_script(raigeki_card_code(), nlohmann::json::parse(buffer.str()), file);
	}

	// 直接从内联 JSON 读出一张卡的脚本(不经过磁盘)
	[[nodiscard]] auto read_inline_script(const domain::CardCode code, const std::string_view text, content::Diagnostics* diagnostics = nullptr) -> std::optional<dsl::CardScript>
	{
		content::CardReaderJson reader{inline_environment.vocabulary};
		auto script = reader.read_card_script(code, nlohmann::json::parse(text), "<inline>");
		if (diagnostics)
		{
			*diagnostics = reader.take_diagnostics();
		}
		return script;
	}

	// 一个在 SPECIAL_SUMMON_SUCCESS 时点发动的怪兽脚本
	[[nodiscard]] auto trigger_monster(const std::string_view effect, const bool optional) -> std::string
	{
		return std::format(
			R"({{"identity":{{"monster":{{"tags":["EFFECT"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}}},"effects":[{{"type":"activated","activation":{{"mode":"trigger","source":[{{"event":"SPECIAL_SUMMON_SUCCESS"}}],"optional":{}}},"effect":[{}]}}]}})",
			optional ? "true" : "false",
			effect
		);
	}

	[[nodiscard]] auto first_activated(const dsl::CardScript& script) noexcept -> const dsl::ActivatedEffect*
	{
		if (script.effects.empty())
		{
			return nullptr;
		}

		return std::get_if<dsl::ActivatedEffect>(&script.effects.front().body);
	}

	[[nodiscard]] auto monster_kind() noexcept -> dsl::CardIdentity::Kind
	{
		return dsl::CardIdentity::Monster
		{
				.attribute = domain::Attribute::EARTH,
				.race = domain::Race::DRAGON,
				.level = domain::LevelRank{4},
				.attack = domain::AttackDefense{1000},
				.defense = domain::AttackDefense{1000},
				.pendulum_scale = std::nullopt,
				.link_marker = std::nullopt,
		};
	}
}

TEST_CASE("execution::EffectExecutor resolves Raigeki on the new state")
{
	constexpr domain::CardCode raigeki_code{12580477};
	constexpr domain::CardCode monster_code{90000001};

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};

	const auto raigeki_script = read_card_script("12580477.json");
	REQUIRE(raigeki_script.has_value());
	REQUIRE(raigeki_script->effects.size() == 1);

	const auto* activated = std::get_if<dsl::ActivatedEffect>(&raigeki_script->effects[0].body);
	REQUIRE(activated != nullptr);

	auto& raigeki = world.create_card(domain::Player::FIRST, raigeki_code);
	auto& own_monster = world.create_card(domain::Player::FIRST, monster_code);
	auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);

	modify.place(own_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, raigeki};

	CHECK(executor.execute(*activated, context));

	CHECK(state::zone_of(opponent_monster) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(own_monster) == domain::Zone::MONSTER);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
}

TEST_CASE("execution::EffectExecutor 先付代价再结算")
{
	constexpr domain::CardCode source_code{70100001};
	constexpr domain::CardCode fodder_code{70100002};
	constexpr domain::CardCode filler_code{70100003};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"cost": [
				{"call": "pick_cost", "args": {"players": ["SELF"], "zones": ["HAND"], "min": 1, "max": 1, "filter": {"call": "is_code", "args": {"card": {"call": "$"}, "code": 70100002}}}, "bind": "cost_cards"},
				{"call": "discard", "args": {"cards": {"var": "cost_cards"}}}
			],
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& fodder = world.create_card(domain::Player::FIRST, fodder_code);
	auto& filler_a = world.create_card(domain::Player::FIRST, filler_code);
	auto& filler_b = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(fodder, {domain::Reason::RULE});
	modify.move_to_deck_top(filler_a, {domain::Reason::RULE});
	modify.move_to_deck_top(filler_b, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	CHECK(executor.execute(*activated, context));

	// 代价:指定的那张被丢弃
	CHECK(state::zone_of(fodder) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(source) == domain::Zone::HAND);
	// 效果:抽一张
	CHECK(state::zone_of(filler_b) == domain::Zone::HAND);
	CHECK(state::zone_of(filler_a) == domain::Zone::DECK);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 2);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
}

TEST_CASE("execution::EffectExecutor 抽两张取卡组顶部的两个实例")
{
	constexpr domain::CardCode spell_code{55144522};
	constexpr domain::CardCode filler_code{70100003};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{spell_code});
	REQUIRE(cards.has_value());
	const auto* effect = cards->find_effect({.code = spell_code, .index = 0});
	REQUIRE(effect != nullptr);
	const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	auto& source = world.create_card(domain::Player::FIRST, spell_code);
	auto& bottom = world.create_card(domain::Player::FIRST, filler_code);
	auto& middle = world.create_card(domain::Player::FIRST, filler_code);
	auto& top = world.create_card(domain::Player::FIRST, filler_code);
	modify.move_to_deck_top(bottom, {domain::Reason::RULE});
	modify.move_to_deck_top(middle, {domain::Reason::RULE});
	modify.move_to_deck_top(top, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	execution::Context probe{domain::Player::FIRST, source};
	probe.mode = execution::InvokeMode::DRY_RUN;
	const auto before = world.hash();
	REQUIRE(executor.execute(*activated, probe));
	CHECK(world.hash() == before);
	CHECK(probe.pending_events.empty());
	CHECK(probe.pending_actions.empty());

	execution::Context context{domain::Player::FIRST, source};
	REQUIRE(executor.execute(*activated, context));
	CHECK(context.pending_actions.empty());

	CHECK(state::zone_of(top) == domain::Zone::HAND);
	CHECK(state::zone_of(middle) == domain::Zone::HAND);
	CHECK(state::zone_of(bottom) == domain::Zone::DECK);
	REQUIRE(context.pending_events.size() == 1);
	const execution::EventWindow window{context.pending_events.front()};
	CHECK(std::get<domain::EventCode>(window.source) == domain::EventCode::CARD_DRAWN);
	CHECK(window.payload.player == domain::Player::FIRST);
	CHECK(window.payload.amount == 2);
	CHECK(window.payload.sole_card() == nullptr);
	REQUIRE(window.payload.cards.size() == 2);
	CHECK(window.payload.cards.front() == top);
	CHECK(window.payload.cards.back() == middle);

	const dsl::Expression event_card{dsl::PrimitiveCall{.primitive = dsl::Primitive::EVENT_CARD, .args = {}}};
	const dsl::Expression event_cards{dsl::PrimitiveCall{.primitive = dsl::Primitive::EVENT_CARDS, .args = {}}};
	execution::Context trigger{domain::Player::FIRST, source};
	CHECK_FALSE(executor.interpreter().evaluate(event_cards, trigger).has_value());
	trigger.event.emplace(dsl::PeriodRef{domain::Phase::DRAW});
	CHECK(trigger.event->payload.cards.empty());
	CHECK(trigger.event->payload.sole_card() == nullptr);
	CHECK_FALSE(executor.interpreter().evaluate(event_card, trigger).has_value());
	CHECK_FALSE(executor.interpreter().evaluate(event_cards, trigger).has_value());
	trigger.event = window;
	CHECK_FALSE(executor.interpreter().evaluate(event_card, trigger).has_value());
	const auto batch = executor.interpreter().evaluate(event_cards, trigger);
	REQUIRE(batch.has_value());
	CHECK(std::get<execution::Group>(*batch) == execution::Group{window.payload.cards});

	const execution::PendingEvent summoned{domain::EventCode::SPECIAL_SUMMON_SUCCESS, source};
	CHECK(summoned.payload.sole_card() == &source);
	trigger.event.emplace(summoned);
	const auto subject = executor.interpreter().evaluate(event_card, trigger);
	REQUIRE(subject.has_value());
	CHECK(std::get<execution::Card>(*subject) == execution::Card{source});
	const auto single = executor.interpreter().evaluate(event_cards, trigger);
	REQUIRE(single.has_value());
	CHECK(std::get<execution::Group>(*single) == execution::Group{state::reference_slots_type{source}});

	// 只剩一张时直接执行效果体,模拟合法发动后卡组余量发生变化
	// - 干跑不判负,实跑先抽走余牌并记录败方,再次抽卡时连抽卡事件也没有
	const auto dry_run = executor.resolve_effect(*activated, probe);
	REQUIRE(dry_run.has_value());
	CHECK(dry_run->losers.empty());
	CHECK(probe.pending_actions.empty());
	CHECK(probe.pending_events.empty());
	CHECK(state::zone_of(bottom) == domain::Zone::DECK);

	execution::Context partial{domain::Player::FIRST, source};
	const auto partial_result = executor.resolve_effect(*activated, partial);
	REQUIRE(partial_result.has_value());
	CHECK(partial_result->losers == utility::EnumMask{domain::Player::FIRST});
	CHECK(partial_result->reason == domain::WinReason::DECK_OUT);
	CHECK(partial.pending_actions.empty());
	REQUIRE(partial.pending_events.size() == 1);
	const execution::EventWindow remaining{partial.pending_events.front()};
	CHECK(remaining.payload.player == domain::Player::FIRST);
	CHECK(remaining.payload.amount == 1);
	CHECK(state::zone_of(bottom) == domain::Zone::HAND);
	CHECK(remaining.payload.sole_card() == &bottom);
	REQUIRE(remaining.payload.cards.size() == 1);
	CHECK(remaining.payload.cards.front() == bottom);

	execution::Context empty{domain::Player::FIRST, source};
	const auto empty_result = executor.resolve_effect(*activated, empty);
	REQUIRE(empty_result.has_value());
	CHECK(empty_result->losers == utility::EnumMask{domain::Player::FIRST});
	CHECK(empty_result->reason == domain::WinReason::DECK_OUT);
	CHECK(empty.pending_actions.empty());
	CHECK(empty.pending_events.empty());
}

TEST_CASE("execution::EffectExecutor 变形壶返回同时抽卡不足的双方")
{
	constexpr domain::CardCode jar{33508719};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar});
	REQUIRE(cards.has_value());
	const auto* effect = cards->find_effect({.code = jar, .index = 0});
	REQUIRE(effect != nullptr);
	const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(domain::Player::FIRST, jar);
	auto& top = world.create_card(domain::Player::SECOND, jar);
	// 先手零张、后手一张:只有后手产生抽卡事件,但败方集合必须包含双方
	modify.move_to_deck_top(top, {domain::Reason::RULE});
	execution::Context context{domain::Player::FIRST, source};
	const auto result = executor.resolve_effect(*activated, context);
	REQUIRE(result.has_value());
	CHECK(result->losers == utility::EnumMask{domain::Player::FIRST, domain::Player::SECOND});
	CHECK(result->reason == domain::WinReason::DECK_OUT);
	CHECK(context.pending_actions.empty());
	REQUIRE(context.pending_events.size() == 1);
	const auto& drawn = context.pending_events.front();
	CHECK(drawn.code == domain::EventCode::CARD_DRAWN);
	CHECK(drawn.payload.player == domain::Player::SECOND);
	CHECK(drawn.payload.sole_card() == &top);
}

TEST_CASE("execution::EffectExecutor 抽卡不足后不再结算可以补牌的连锁一")
{
	constexpr domain::CardCode refill{70500048};
	constexpr domain::CardCode draw_two{70500044};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{refill, draw_two});
	REQUIRE(cards.has_value());

	// 直接构造连锁二开始结算时的局面,省略先前消耗卡组的连锁三
	// - 连锁二要求抽二,只有恰好抽足时才轮到连锁一将墓地五张放回卡组再抽一张
	for (const auto remaining: {0uz, 1uz, 2uz})
	{
		CAPTURE(remaining);
		state::State world{};
		state::Modify modify{world};
		const state::Query query{world};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
		auto& spell = world.create_card(first, refill);
		auto& trap = world.create_card(second, draw_two);
		for (auto index = 0uz; index < 5; ++index)
		{
			modify.move_to_graveyard(world.create_card(first, refill), {domain::Reason::RULE});
		}
		for (auto index = 0uz; index < remaining; ++index)
		{
			modify.move_to_deck_top(world.create_card(first, refill), {domain::Reason::RULE});
		}
		execution::Chain chain{};
		chain.emplace_back(first, domain::EffectSpeed::NORMAL, spell, dsl::EffectRef{.code = refill, .index = 0}, execution::Context{first, spell});
		chain.emplace_back(second, domain::EffectSpeed::QUICK, trap, dsl::EffectRef{.code = draw_two, .index = 0}, execution::Context{second, trap});
		const auto resolved = executor.resolve(chain);
		REQUIRE(resolved.has_value());
		if (remaining == 2)
		{
			CHECK(resolved->losers.empty());
			CHECK(query.count_zone_card(first, domain::Zone::GRAVEYARD) == 0);
			CHECK(query.count_zone_card(first, domain::Zone::DECK) == 4);
			CHECK(query.count_zone_card(first, domain::Zone::HAND) == 3);
			continue;
		}
		CHECK(resolved->losers == utility::EnumMask{first});
		CHECK(resolved->reason == domain::WinReason::DECK_OUT);
		CHECK(chain.front().context().pending_events.empty());
		CHECK(query.count_zone_card(first, domain::Zone::GRAVEYARD) == 5);
		CHECK(query.count_zone_card(first, domain::Zone::DECK) == 0);
		CHECK(query.count_zone_card(first, domain::Zone::HAND) == remaining);
	}
}

TEST_CASE("execution::EffectExecutor 结算选择空组只跳过依赖选卡的分支")
{
	constexpr domain::CardCode code{70100004};
	constexpr auto player = domain::Player::FIRST;
	// 在送墓分支外追加回复,区分空组与提前结束整个效果
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":1,"max":1},"bind":"selected"},
		{"if":{"gt":[{"call":"group_size","args":{"group":{"var":"selected"}}},0]},"then":[
			{"call":"send_to_graveyard","args":{"cards":{"var":"selected"}}}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{player, world.create_card(player, code)};
	modify.set_life_points(player, 8000);
	SUBCASE("无候选时不询问")
	{
		REQUIRE(executor.resolve_effect(*activated, context));
		CHECK(selector.calls == 0);
		CHECK(query.count_zone_card(player, domain::Zone::GRAVEYARD) == 0);
	}
	SUBCASE("有候选时只询问一次")
	{
		auto& candidate = world.create_card(player, code);
		modify.move_to_deck_top(candidate, {domain::Reason::RULE});
		SUBCASE("必须选一张却返回空组是错误")
		{
			selector.decline_selection = true;
			CHECK_FALSE(executor.resolve_effect(*activated, context));
			CHECK(selector.calls == 1);
			CHECK(state::zone_of(candidate) == domain::Zone::DECK);
			CHECK(query.life_points(player) == 8000);
			return;
		}
		SUBCASE("选到的卡送墓")
		{
			REQUIRE(executor.resolve_effect(*activated, context));
			CHECK(selector.calls == 1);
			CHECK(state::zone_of(candidate) == domain::Zone::GRAVEYARD);
		}
	}
	CHECK(query.life_points(player) == 9000);
}

TEST_CASE("execution::EffectExecutor 空组与单张及多张的数量查询")
{
	constexpr domain::CardCode code{70100005};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":0,"max":2}},
		{"call":"recover_life","args":{"players":["SELF"],"amount":{"call":"group_size","args":{"group":{"call":"find_cards","args":{"players":["SELF"],"zones":["DECK"]}}}}}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	for (auto count = 0; count <= 2; ++count)
	{
		CAPTURE(count);
		if (count != 0)
		{
			modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});
		}
		modify.set_life_points(player, 8000);
		selector.calls = 0;
		execution::Context context{player, source};
		REQUIRE(executor.resolve_effect(*activated, context));
		CHECK(query.life_points(player) == 8000 + count);
		CHECK(selector.calls == (count == 0 ? 0 : 1));
	}
}

TEST_CASE("execution::DSL 直接构造与 JSON 读取的程序按相同规则校验和执行")
{
	constexpr domain::CardCode code{70100006};
	dsl::CardScript direct{.identity = dsl::CardIdentity{code, dsl::CardIdentity::Spell{}, {domain::CardSubtype::NORMAL}}};
	dsl::ActivatedEffect activated{};
	activated.condition = dsl::Expression{dsl::Literal{.value = true}};
	dsl::ActionCall payment{.primitive = dsl::Primitive::PAY_LIFE};
	payment.args.push_back(dsl::Expression{dsl::Literal{.value = std::int64_t{500}}});
	activated.cost.emplace_back(std::move(payment));
	auto json = nlohmann::json::parse(R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},"condition":true,
			"cost":[{"call":"pay_life","args":{"amount":500}}],"effect":[]}]
	})");
	auto& effect = json["effects"][0];
	auto& action = std::get<dsl::ActionCall>(activated.cost.front());
	auto valid = false;
	SUBCASE("合法支付")
	{
		valid = true;
	}
	SUBCASE("条件不能直接返回卡片")
	{
		activated.condition = dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::EVENT_CARD}};
		effect["condition"] = {{"call", "event_card"}};
	}
	SUBCASE("离开候选作用域")
	{
		dsl::PrimitiveCall query{.primitive = dsl::Primitive::IS_FACE_UP};
		query.args.push_back(dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::CANDIDATE_CARD}});
		activated.condition = dsl::Expression{std::move(query)};
		effect["condition"] = nlohmann::json::parse(R"({"call":"is_face_up","args":{"card":{"call":"$"}}})");
	}
	SUBCASE("支付金额类型错误")
	{
		action.args.front() = dsl::Expression{dsl::Literal{.value = false}};
		effect["cost"][0]["args"]["amount"] = false;
	}
	SUBCASE("缺少必填参数")
	{
		action.args.clear();
		effect["cost"][0]["args"].clear();
	}
	SUBCASE("查询不能作为动作")
	{
		action = {.primitive = dsl::Primitive::THIS_CARD};
		effect["cost"][0] = {{"call", "this_card"}};
	}
	SUBCASE("动作不能作为查询")
	{
		activated.condition = dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::PAY_HALF_LIFE}};
		effect["condition"] = {{"call", "pay_half_life"}};
	}
	SUBCASE("支付阶段错误")
	{
		activated.effect.swap(activated.cost);
		effect["effect"].swap(effect["cost"]);
	}
	SUBCASE("无返回值不能绑定")
	{
		action.binding = dsl::BindingId{1};
		effect["cost"][0]["bind"] = "paid";
	}
	SUBCASE("引用未定义的绑定")
	{
		action.args.front() = dsl::Expression{dsl::BindingRef{dsl::BindingId{1}}};
		effect["cost"][0]["args"]["amount"] = {{"var", "missing"}};
	}
	SUBCASE("绑定的整数不能用于布尔条件")
	{
		dsl::ActionCall draw{.primitive = dsl::Primitive::DRAW, .binding = dsl::BindingId{1}};
		const auto* players = inline_environment.vocabulary.types().find("players");
		REQUIRE(players != nullptr);
		draw.args.emplace_back(dsl::EnumSetConstant{.type = players->id, .mask = 1});
		draw.args.emplace_back(dsl::Literal{.value = std::int64_t{1}});
		activated.effect.emplace_back(std::move(draw));
		activated.effect.emplace_back(dsl::Guard{dsl::Expression{dsl::BindingRef{dsl::BindingId{1}}}});
		effect["effect"] = nlohmann::json::parse(R"([{"call":"draw","args":{"players":["SELF"],"count":1},"bind":"count"},{"guard":{"var":"count"}}])");
	}
	SUBCASE("卡种与标签不符")
	{
		direct.identity.subtypes.add_with(domain::CardSubtype::COUNTER);
		json["identity"]["spell"]["tags"].push_back("COUNTER");
	}

	direct.effects.push_back({.index = 0, .body = std::move(activated)});
	const auto error = content::validate_script(inline_environment.vocabulary, direct, "<direct>");
	content::Diagnostics diagnostics{};
	const auto parsed = read_inline_script(code, json.dump(), &diagnostics);
	REQUIRE(error.has_value() == !valid);
	REQUIRE(parsed.has_value() == valid);
	if (!valid)
	{
		CHECK(error->path.starts_with("<direct>."));
		REQUIRE_FALSE(diagnostics.empty());
		CHECK(diagnostics.front().path.starts_with("<inline>."));
		return;
	}

	for (const auto* script: std::array<const dsl::CardScript*, 2>{&direct, &*parsed})
	{
		state::State world{};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		constexpr auto player = domain::Player::FIRST;
		state::Modify{world}.set_life_points(player, 8000);
		execution::Context context{player, world.create_card(player, code)};
		const auto* body = first_activated(*script);
		REQUIRE(body != nullptr);
		REQUIRE(executor.execute(*body, context).has_value());
		CHECK(state::Query{world}.life_points(player) == 7500);
	}
}

TEST_CASE("execution::DSL 缺少当前事件时保留未知判定")
{
	constexpr domain::CardCode code{70500026};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	const auto* activated = first_activated(*cards->find_script(code));
	REQUIRE(activated != nullptr);
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	constexpr auto player = domain::Player::FIRST;
	state::Modify{world}.set_life_points(player, 8000);
	execution::Context context{player, world.create_card(player, code)};
	CHECK(executor.can_activate(*activated, context).verdict == execution::Feasibility::UNKNOWN);
}

TEST_CASE("execution::DSL 拒绝在分支中把抽卡张数当作卡片组")
{
	constexpr domain::CardCode code{70100006};
	// 绑定的实抽数是整数,不能当成卡片组
	content::Diagnostics errors{};
	const auto script = read_inline_script(
		code,
		trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":1},"bind":"drawn"},
		{"if":true,"then":[{"guard":{"gt":[{"call":"group_size","args":{"group":{"var":"drawn"}}},0]}}]}
	)",
		                false),
		&errors
	);
	CHECK_FALSE(script.has_value());
	REQUIRE(errors.size() == 1);
	CHECK(errors.front().path == "<inline>.effects[0].effect[1].then[0].guard.gt[0].args.group");
}

TEST_CASE("execution::Interpreter 嵌套筛选在短路和失败后恢复外围候选")
{
	constexpr domain::CardCode code{70100006};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{
			"type":"activated","activation":{"mode":"activation"},
			"condition":{"call":"exists_matching","args":{
				"players":["SELF"],"zones":["HAND"],"min":1,
				"filter":{"and":[
					{"call":"exists_matching","args":{
						"players":["SELF"],"zones":["GRAVEYARD"],"min":1,
						"filter":{"or":[
							{"ne":[{"call":"$"},{"call":"this_card"}]},
							{"eq":[{"call":"$"},{"call":"event_card"}]}
						]}
					}},
					{"eq":[{"call":"$"},{"call":"this_card"}]}
				]}
			}},"effect":[]
		}]
	})");
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	REQUIRE(activated->condition.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	auto& other = world.create_card(player, code);
	execution::Context context{player, source};
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_graveyard(other, {domain::Reason::RULE});
	// 内层候选是另一张同名卡,短路跳过缺失的事件卡。回到外层后 $ 应重新指向来源
	const auto value = executor.interpreter().evaluate(*activated->condition, context);
	REQUIRE(value.has_value());
	CHECK(std::get<execution::Boolean>(*value));
	CHECK(context.frame.element_scopes.empty());

	// 交换两张卡后内层必须读取事件卡,失败时也要退出两层作用域
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	modify.move_to_hand(other, {domain::Reason::RULE});
	CHECK_FALSE(executor.interpreter().evaluate(*activated->condition, context).has_value());
	CHECK(context.frame.element_scopes.empty());
}

TEST_CASE("execution::Interpreter 作用域参数之后的普通实参仍在选卡前求值")
{
	constexpr domain::CardCode code{70100006};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{
			"type":"activated","activation":{"mode":"activation"},
			"target":[{"call":"pick_target","args":{
				"players":["SELF"],"zones":["HAND"],"min":1,"max":1,
				"filter":true,"exclude_source":{"eq":[{"call":"event_card"},{"call":"this_card"}]}
			},"bind":"target"}],"effect":[]
		}]
	})");
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	auto& other = world.create_card(player, code);
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(other, {domain::Reason::RULE});
	execution::Context context{player, source};
	CHECK_FALSE(executor.interpreter().execute(activated->target, context).has_value());
	CHECK(context.frame.bindings.empty());
	CHECK(selector.calls == 0);

	context.event.emplace(domain::EventCode::RETURNED_TO_HAND, source);
	REQUIRE(executor.can_activate(*activated, context).feasible());
	CHECK(selector.calls == 0);
	REQUIRE(executor.activate(*activated, context));
	CHECK(selector.calls == 1);
	REQUIRE(context.frame.bindings.size() == 1);
	const auto selected = std::get<execution::Targets>(context.frame.bindings.begin()->second).related();
	REQUIRE(selected.size() == 1);
	CHECK(&selected.begin()->get() == &other);
}

TEST_CASE("execution::DSL 嵌套条件缺少事件卡时求值失败向上传播")
{
	constexpr domain::CardCode code{70100006};
	const auto script = read_inline_script(
		code,
		trigger_monster(R"(
		{"if":true,"then":[{"guard":{"call":"is_face_up","args":{"card":{"call":"event_card"}}}}]}
	)",
		                false)
	);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, world.create_card(domain::Player::FIRST, code)};
	CHECK_FALSE(executor.resolve_effect(*activated, context));
}

TEST_CASE("execution::Interpreter 循环内提前返回保留此前抽卡不足的结果")
{
	constexpr domain::CardCode code{70100007};
	constexpr auto player = domain::Player::FIRST;
	// 卡组只剩一张,应抽二。相同绑定比较两次,循环第二次返回,第三次和循环后都不再回复
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":2},"bind":"drawn"},
		{"if":{"gt":[{"var":"drawn"},0]},"then":[
			{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"item","do":[
				{"call":"recover_life","args":{"players":["SELF"],"amount":100}},
				{"if":{"eq":[{"var":"drawn"},1]},"then":[
					{"guard":{"not":{"call":"is_code","args":{"card":{"var":"item"},"code":70100008}}}}
				]}
			]}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	modify.set_life_points(player, 8000);
	modify.move_to_hand(world.create_card(player, code), {domain::Reason::RULE});
	modify.move_to_hand(world.create_card(player, domain::CardCode{70100008}), {domain::Reason::RULE});
	modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});
	execution::Context probe{player, source};
	probe.mode = execution::InvokeMode::DRY_RUN;
	const auto dry_run = executor.resolve_effect(*activated, probe);
	REQUIRE(dry_run.has_value());
	CHECK(dry_run->losers.empty());
	REQUIRE(probe.frame.bindings.size() == 1);
	CHECK(std::get<execution::Integer>(probe.frame.bindings.begin()->second) == execution::Integer{0});
	CHECK(query.life_points(player) == 8000);
	CHECK(probe.pending_events.empty());
	execution::Context context{player, source};
	const auto result = executor.resolve_effect(*activated, context);
	REQUIRE(result.has_value());
	CHECK(result->losers == utility::EnumMask{player});
	CHECK(result->reason == domain::WinReason::DECK_OUT);
	CHECK(query.life_points(player) == 8200);
	CHECK(query.count_zone_card(player, domain::Zone::HAND) == 3);
}

TEST_CASE("execution::Interpreter 下一轮迭代正常返回保留上一轮的败方")
{
	constexpr domain::CardCode code{70100009};
	constexpr auto player = domain::Player::FIRST;
	// 第一轮抽不足一张,第二轮不再抽卡。用回复次数确认Guard返回的位置
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"item","do":[
			{"call":"recover_life","args":{"players":["SELF"],"amount":100}},
			{"guard":{"call":"is_code","args":{"card":{"var":"item"},"code":70100009}}},
			{"call":"draw","args":{"players":["SELF"],"count":1}}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{player, world.create_card(player, code)};
	modify.set_life_points(player, 8000);
	modify.move_to_hand(world.create_card(player, code), {domain::Reason::RULE});
	modify.move_to_hand(world.create_card(player, domain::CardCode{70100008}), {domain::Reason::RULE});
	const auto result = executor.resolve_effect(*activated, context);
	REQUIRE(result.has_value());
	CHECK(result->losers == utility::EnumMask{player});
	CHECK(result->reason == domain::WinReason::DECK_OUT);
	CHECK(query.life_points(player) == 8200);
}

TEST_CASE("execution::Interpreter 无法表示的混合败因不按最后一条语句判胜")
{
	// 只测试解释器对未支持组合的报错,不以该夹具推断实卡胜负
	constexpr domain::CardCode code{70100012};
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":1}},
		{"call":"effect_damage","args":{"players":["OPPONENT"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, world.create_card(domain::Player::FIRST, code)};
	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 1000);
	CHECK_FALSE(executor.resolve_effect(*activated, context));
	CHECK(state::Query{world}.life_points(domain::Player::SECOND) == 0);
}

TEST_CASE("execution::EffectExecutor D1 祭司只在自身召唤成功时回收光属性一星调整")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode stone{79814787};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{priest, stone});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& previous = world.create_card(player, priest);
	auto& summoned = world.create_card(player, priest);
	auto& tuner = world.create_card(player, stone);
	modify.place(previous, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(summoned, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, summoned};
	const auto triggered = executor.collect_triggered(window, player);
	REQUIRE(triggered.size() == 1);
	CHECK(triggered.front().instance.card() == summoned);
	execution::Chain chain{};
	// 触发条件成立,墓地没有合法对象时仍不能入链
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	CHECK(chain.empty());
	CHECK(selector.calls == 0);
	modify.move_to_graveyard(tuner, {domain::Reason::RULE});
	window.current = false;
	CHECK(executor.collect_triggered(window, player).empty());
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	REQUIRE(chain.size() == 1);
	REQUIRE(executor.resolve(chain).has_value());
	CHECK(state::zone_of(tuner) == domain::Zone::HAND);
}

namespace
{
	class SummonSelector final : public TestSelector
	{
	public:
		std::vector<execution::Group> offered{};
		std::size_t locations{};
		std::size_t positions{};
		const state::CardInstance* monster{};
		std::optional<domain::Position> position{domain::Position::FACE_UP_DEFENSE};

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			offered.emplace_back(decision.candidates.begin(), decision.candidates.end());
			return TestSelector::select_cards(decision);
		}

		[[nodiscard]] auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::MonsterLocation> override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK_FALSE(decision.candidates.empty());
			monster = &decision.card.get();
			++locations;
			return decision.candidates.empty() ? std::nullopt : std::optional{decision.candidates.back()};
		}

		[[nodiscard]] auto select_monster_position(const execution::MonsterPositionDecision& decision) noexcept -> std::optional<domain::Position> override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK(monster == &decision.card.get());
			CHECK(locations == 1);
			CHECK(state::zone_of(decision.card) != domain::Zone::MONSTER);
			constexpr std::array expected{domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE};
			CHECK(std::ranges::equal(decision.candidates, expected));
			++positions;
			return position;
		}
	};
}

TEST_CASE("execution::EffectExecutor D1 祭司以自身支付代价,送墓与特殊召唤同时处理")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode alternative{38517737};
	constexpr domain::CardCode dragon{89631139};
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::MonsterPlacement slot{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{priest, spirit, fusion, dragon, alternative});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = priest, .index = 1});
	REQUIRE(definition != nullptr);
	const auto& effect = std::get<dsl::ActivatedEffect>(definition->body);

	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& other = world.create_card(player, priest);
	auto& source = world.create_card(player, priest);
	modify.move_to_graveyard(other, {domain::Reason::RULE});
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	execution::Context context{player, source};
	auto target_code = spirit;
	auto candidate_code = spirit;
	bool no_target = false;
	bool lost_target = false;
	bool lost_candidate = false;
	SUBCASE("没有合法对象时不支付代价")
	{
		no_target = true;
	}
	SUBCASE("排除刚送墓的实例,保留另一张同名卡") {}
	SUBCASE("问答18317,送墓的亚白龙以外的同名卡可以苏生")
	{
		target_code = alternative;
		candidate_code = alternative;
	}
	SUBCASE("主要怪兽区已满,送墓对象后腾出空位")
	{
		for (const auto column: domain::field_columns | std::views::drop(1))
		{
			modify.place(world.create_card(player, dragon), domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK});
		}
	}
	SUBCASE("普通青眼白龙不要求正规召唤经历")
	{
		candidate_code = dragon;
	}
	SUBCASE("正规融合召唤后送墓的究极龙可以苏生")
	{
		candidate_code = fusion;
	}
	SUBCASE("对象离场再回来,不再送墓和苏生")
	{
		lost_target = true;
	}
	SUBCASE("苏生候选离开墓地,仍送墓但不能苏生原对象")
	{
		lost_candidate = true;
	}
	auto& target = world.create_card(player, target_code);
	modify.place(target, slot);
	// 即使场上的对象本身是青眼,发动前墓地也须有可苏生的青眼
	CHECK(executor.can_activate(effect, context).rejected());
	auto& improper = world.create_card(player, fusion);
	modify.move_to_graveyard(improper, {domain::Reason::RULE});
	CHECK(executor.can_activate(effect, context).rejected());

	auto& candidate = world.create_card(player, candidate_code);
	constexpr domain::MonsterPlacement second{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	if (candidate_code == alternative)
	{
		// 两张亚白龙都已用自身手续特殊召唤,只有正在处理的对象须被排除
		modify.place(candidate, second);
		for (auto* card: {&target, &candidate})
		{
			modify.set_summon_record(*card, {domain::CardSubtype::SPECIAL_SUMMON}, player, domain::SummonMethod::RULE_SPECIAL, domain::HandPlacement{}, {});
		}
	}
	if (candidate_code == fusion)
	{
		modify.place(candidate, second);
		modify.set_summon_record(candidate, {domain::CardSubtype::FUSION}, player, domain::SummonMethod::FUSION, domain::ExtraDeckPlacement{}, {});
	}
	modify.move_to_graveyard(candidate, {domain::Reason::RULE});
	if (no_target)
	{
		modify.move_to_hand(target, {domain::Reason::RULE});
		CHECK_FALSE(executor.activate(effect, context));
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(selector.offered.empty());
		return;
	}
	REQUIRE(executor.can_activate(effect, context).feasible());
	CHECK(selector.offered.empty());
	REQUIRE(executor.activate(effect, context));
	CHECK(state::zone_of(source) == domain::Zone::DECK);
	CHECK(source.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(state::zone_of(other) == domain::Zone::GRAVEYARD);
	CHECK(selector.offered.size() == 1);
	REQUIRE(context.pending_events.size() == 1);
	CHECK(context.pending_events.front().payload.sole_card() == &source);
	CHECK(context.pending_events.front().stage == execution::PendingEvent::Stage::ACTIVATION);
	if (lost_target)
	{
		modify.move_to_hand(target, {domain::Reason::RULE});
		modify.place(target, slot);
	}
	if (lost_candidate)
	{
		modify.move_to_hand(candidate, {domain::Reason::RULE});
	}
	REQUIRE(executor.resolve_effect(effect, context).has_value());
	CHECK(state::zone_of(target) == (lost_target ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
	if (lost_target || lost_candidate)
	{
		CHECK(selector.offered.size() == 1);
		CHECK(context.pending_events.size() == (lost_target ? 1 : 2));
		CHECK(state::zone_of(candidate) == (lost_candidate ? domain::Zone::HAND : domain::Zone::GRAVEYARD));
		return;
	}
	REQUIRE(selector.offered.size() == 2);
	REQUIRE(selector.offered.back().size() == 1);
	CHECK(&selector.offered.back().begin()->get() == &candidate);
	CHECK(state::zone_of(candidate) == domain::Zone::MONSTER);
	CHECK(domain::is_face_up_defense(candidate.placement()));
	CHECK(selector.positions == 1);
	REQUIRE(context.pending_events.size() == 3);
	CHECK(context.pending_events[1].code == domain::EventCode::SENT_TO_GRAVEYARD);
	CHECK_FALSE(context.pending_events[1].same_batch);
	CHECK(context.pending_events[2].code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
	CHECK(context.pending_events[2].same_batch);
}

TEST_CASE("execution::EffectExecutor D2 死者苏生在自身链环处理时重查空位与对象关联")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode cry{87025064};
	constexpr domain::CardCode dragon{89631139};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, cry, dragon});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	for (const auto column: domain::field_columns | std::views::drop(1))
	{
		modify.place(world.create_card(player, dragon), domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK});
	}
	auto& spell = world.create_card(player, reborn);
	modify.place(spell, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	auto& target = world.create_card(domain::Player::SECOND, dragon);
	modify.move_to_graveyard(target, {domain::Reason::RULE});
	execution::Chain chain{};
	REQUIRE(executor.commit_link(chain, {player, domain::EffectSpeed::NORMAL, spell, {.code = reborn, .index = 0}, {player, spell}}).feasible());
	CHECK(selector.calls == 1);
	SUBCASE("银龙的轰咆占用最后一格,只有第二环特殊召唤成功")
	{
		auto& response = world.create_card(player, cry);
		modify.place(response, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
		auto& other = world.create_card(player, dragon);
		modify.move_to_graveyard(other, {domain::Reason::RULE});
		REQUIRE(executor.commit_link(chain, {player, domain::EffectSpeed::QUICK, response, {.code = cry, .index = 0}, {player, response}}).feasible());
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(selector.calls == 2);
		CHECK(state::zone_of(other) == domain::Zone::MONSTER);
		CHECK(selector.locations == 1);
		CHECK(selector.positions == 1);
		const auto& events = chain.back().context().pending_events;
		REQUIRE(events.size() == 1);
		CHECK(events.front().code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
		CHECK(events.front().payload.sole_card() == &other);
	}
	SUBCASE("对象离墓后回到墓地,不重新选卡")
	{
		modify.move_to_hand(target, {domain::Reason::EFFECT});
		modify.move_to_graveyard(target, {domain::Reason::EFFECT});
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(selector.calls == 1);
		CHECK(selector.locations == 0);
		CHECK(selector.positions == 0);
	}
	CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
	CHECK(chain.front().context().pending_events.empty());
}

TEST_CASE("execution::EffectExecutor D2 死者苏生先决定落点,再由发动方选择合法表示")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode link{70200020};
	constexpr auto player = domain::Player::FIRST;
	const TempDirectory directory{"cg-interp-reborn"};
	write_script(
		directory.path(),
		"70200020.json",
		R"({"identity":{"monster":{"attribute":"EARTH","race":"CYBERSE","level":1,"attack":1000,"defense":0,"link_marker":["BOTTOM"]}},"effects":[]})"
	);
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, dragon, link});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = reborn, .index = 0});
	REQUIRE(definition != nullptr);
	const auto& effect = std::get<dsl::ActivatedEffect>(definition->body);
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& spell = world.create_card(player, reborn);
	modify.place(spell, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	auto code = dragon;
	SUBCASE("表侧守备表示苏生对方怪兽") {}
	SUBCASE("链接怪兽直接攻击表示")
	{
		code = link;
	}
	SUBCASE("拒绝非法表示")
	{
		selector.position = domain::Position::FACE_DOWN_DEFENSE;
	}
	SUBCASE("必须选择时不能放弃")
	{
		selector.position.reset();
	}
	auto& target = world.create_card(domain::Player::SECOND, code);
	if (code == link)
	{
		modify.place(target, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.set_summon_record(target, {domain::CardSubtype::LINK}, domain::Player::SECOND, domain::SummonMethod::LINK, domain::ExtraDeckPlacement{}, {});
	}
	modify.move_to_graveyard(target, {domain::Reason::RULE});
	execution::Context context{player, spell};
	REQUIRE(executor.activate(effect, context));
	const auto before = world.hash();
	auto scratch = context;
	scratch.mode = execution::InvokeMode::DRY_RUN;
	REQUIRE(executor.resolve_effect(effect, scratch).has_value());
	CHECK(world.hash() == before);
	CHECK(selector.locations == 0);
	CHECK(selector.positions == 0);
	CHECK(scratch.pending_events.empty());

	const auto resolved = executor.resolve_effect(effect, context);
	CHECK(selector.calls == 1);
	CHECK(selector.locations == 1);
	CHECK(selector.positions == (code == link ? 0 : 1));
	CHECK(selector.monster == &target);
	if (selector.position != domain::Position::FACE_UP_DEFENSE)
	{
		CHECK_FALSE(resolved.has_value());
		CHECK(world.hash() == before);
		CHECK(context.pending_events.empty());
		return;
	}
	REQUIRE(resolved.has_value());
	CHECK(target.controller() == player);
	REQUIRE(state::zone_of(target) == domain::Zone::MONSTER);
	const auto& placement = std::get<domain::MonsterPlacement>(target.placement());
	CHECK(placement.column == domain::field_columns.back());
	CHECK(placement.position == (code == link ? domain::Position::FACE_UP_ATTACK : domain::Position::FACE_UP_DEFENSE));
	REQUIRE(context.pending_events.size() == 1);
	CHECK(context.pending_events.front().code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
	CHECK(context.pending_events.front().payload.sole_card() == &target);
}

TEST_CASE("execution::EffectExecutor D2 巨大老鼠只以攻击表示特殊召唤,不选择表示形式")
{
	constexpr domain::CardCode rat{97017120};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{rat});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = rat, .index = 0});
	REQUIRE(definition != nullptr);
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, rat);
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	auto& other = world.create_card(player, rat);
	modify.move_to_deck_top(other, {domain::Reason::RULE});
	execution::Context context{player, source};
	REQUIRE(executor.resolve_effect(std::get<dsl::ActivatedEffect>(definition->body), context).has_value());
	CHECK(selector.calls == 1);
	CHECK(selector.locations == 1);
	CHECK(selector.positions == 0);
	CHECK(domain::is_face_up_attack(other.placement()));
}

TEST_CASE("execution::EffectExecutor 龙之灵庙先检查第一组再决定是否继续选卡")
{
	constexpr domain::CardCode shrine{41620959};
	constexpr domain::CardCode dragon{89631139};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon});
	REQUIRE(cards.has_value());
	const auto* effect = cards->find_effect({.code = shrine, .index = 0});
	REQUIRE(effect != nullptr);
	const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
	REQUIRE(activated != nullptr);

	// 发动时有两只青眼白龙,在效果处理前移走零至两只。仅当还有第二只时才询问追加送墓
	for (const auto remaining: {0uz, 1uz, 2uz})
	{
		CAPTURE(remaining);
		state::State world{};
		state::Modify modify{world};
		const state::Query query{world};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
		execution::Context context{player, world.create_card(player, shrine)};
		auto& first = world.create_card(player, dragon);
		auto& second = world.create_card(player, dragon);
		modify.move_to_deck_top(first, {domain::Reason::RULE});
		modify.move_to_deck_top(second, {domain::Reason::RULE});
		REQUIRE(executor.activate(*activated, context));
		if (remaining < 2)
		{
			modify.move_to_hand(second, {domain::Reason::RULE});
		}
		if (remaining == 0)
		{
			modify.move_to_hand(first, {domain::Reason::RULE});
		}
		const auto result = executor.resolve_effect(*activated, context);
		REQUIRE(result.has_value());
		CHECK(result->losers.empty());
		CHECK(selector.calls == remaining);
		CHECK(query.count_zone_card(player, domain::Zone::GRAVEYARD) == remaining);
		CHECK(query.count_zone_card(player, domain::Zone::DECK) == 0);
	}
}

TEST_CASE("execution::EffectExecutor 连锁抽完卡组后愚蠢的埋葬没有候选也能正常结束")
{
	constexpr domain::CardCode burial{81439173};
	constexpr domain::CardCode draw_two{70500044};
	constexpr domain::CardCode monster{70500045};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{burial, draw_two, monster});
	REQUIRE(cards.has_value());
	constexpr dsl::EffectRef effect{.code = burial, .index = 0};
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
	REQUIRE(activated != nullptr);

	// 发动时都有怪兽可选,连锁二抽走两张后分别剩零只和一只
	// - 前者不询问,后者选择一次并送墓,两组都应正常结算
	for (const auto count: {2uz, 3uz})
	{
		CAPTURE(count);
		state::State world{};
		state::Modify modify{world};
		const state::Query query{world};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
		auto& spell = world.create_card(first, burial);
		auto& trap = world.create_card(second, draw_two);
		for (auto index = 0uz; index < count; ++index)
		{
			modify.move_to_deck_top(world.create_card(first, monster), {domain::Reason::RULE});
		}
		execution::Context context{first, spell};
		REQUIRE(executor.activate(*activated, context));
		execution::Chain chain{};
		chain.emplace_back(first, domain::EffectSpeed::NORMAL, spell, effect, std::move(context));
		chain.emplace_back(second, domain::EffectSpeed::QUICK, trap, dsl::EffectRef{.code = draw_two, .index = 0}, execution::Context{second, trap});
		const auto resolved = executor.resolve(chain);
		REQUIRE(resolved.has_value());
		CHECK(resolved->losers.empty());
		CHECK(selector.calls == count - 2);
		CHECK(query.count_zone_card(first, domain::Zone::DECK) == 0);
		CHECK(query.count_zone_card(first, domain::Zone::HAND) == 2);
		CHECK(query.count_zone_card(first, domain::Zone::GRAVEYARD) == count - 2);
	}
}

TEST_CASE("execution::EffectExecutor 抽二魔法在支付弃牌代价前检查卡组余量")
{
	constexpr domain::CardCode trade_in{38120068};
	constexpr domain::CardCode consonance{39701395};
	// 抵价购物要求等级8,用岩石族验证没有额外的龙族限制
	constexpr domain::CardCode level_eight{70500045};
	constexpr domain::CardCode tuner{71039903};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{trade_in, consonance, level_eight, tuner});
	REQUIRE(cards.has_value());

	for (const auto spell: {trade_in, consonance})
	{
		const auto* effect = cards->find_effect({.code = spell, .index = 0});
		REQUIRE(effect != nullptr);
		const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
		REQUIRE(activated != nullptr);
		state::State world{};
		state::Modify modify{world};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
		constexpr auto player = domain::Player::FIRST;
		auto& source = world.create_card(player, spell);
		auto& cost = world.create_card(player, spell == trade_in ? level_eight : tuner);
		auto& bottom = world.create_card(player, spell);
		auto& top = world.create_card(player, spell);
		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.move_to_hand(cost, {domain::Reason::RULE});
		modify.move_to_deck_top(bottom, {domain::Reason::RULE});
		execution::Context context{player, source};
		const auto before = world.hash();
		CHECK_FALSE(executor.can_activate(*activated, context).feasible());
		CHECK_FALSE(executor.activate(*activated, context));
		CHECK(selector.calls == 0);
		CHECK(context.pending_events.empty());
		CHECK(world.hash() == before);

		// 余量补足后单独移走代价,确认pick_cost的干跑仍会拦住无法支付的发动
		modify.move_to_deck_top(top, {domain::Reason::RULE});
		modify.move_to_graveyard(cost, {domain::Reason::RULE});
		CHECK_FALSE(executor.can_activate(*activated, context).feasible());
		modify.move_to_hand(cost, {domain::Reason::RULE});
		REQUIRE(executor.can_activate(*activated, context).feasible());
		CHECK(selector.calls == 0);
		REQUIRE(executor.execute(*activated, context));
		CHECK(selector.calls == 1);
		CHECK(state::zone_of(cost) == domain::Zone::GRAVEYARD);
		CHECK(state::zone_of(top) == domain::Zone::HAND);
		CHECK(state::zone_of(bottom) == domain::Zone::HAND);
	}
}

TEST_CASE("execution::EffectExecutor 造成伤害/回复生命/抽卡")
{
	constexpr domain::CardCode source_code{70100010};
	constexpr domain::CardCode filler_code{70100011};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"effect": [
				{"call": "effect_damage", "args": {"players": ["OPPONENT"], "amount": 200}},
				{"call": "recover_life", "args": {"players": ["SELF"], "amount": 300}},
				{"call": "draw", "args": {"players": ["SELF"], "count": 1}}
			]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& filler_a = world.create_card(domain::Player::FIRST, filler_code);
	auto& filler_b = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_deck_top(filler_a, {domain::Reason::RULE});
	modify.move_to_deck_top(filler_b, {domain::Reason::RULE});

	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 8000);

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	CHECK(executor.execute(*activated, context));

	CHECK(query.life_points(domain::Player::FIRST) == 8300);
	CHECK(query.life_points(domain::Player::SECOND) == 7800);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 2);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 1);
}

TEST_CASE("execution::EffectExecutor 从卡组检索并加入手牌")
{
	constexpr domain::CardCode source_code{70100020};
	constexpr domain::CardCode other_code{70100021};
	constexpr domain::CardCode target_code{70500001};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{target_code});
	REQUIRE(cards.has_value());

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"effect": [
				{"call": "add_to_hand", "args": {"cards": {"call": "find_cards", "args": {"players": ["SELF"], "zones": ["DECK"], "filter": {"call": "is_code", "args": {"card": {"call": "$"}, "code": 70500001}}}}}}
			]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& other = world.create_card(domain::Player::FIRST, other_code);
	auto& target = world.create_card(domain::Player::FIRST, target_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_deck_top(other, {domain::Reason::RULE});
	modify.move_to_deck_top(target, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *cards};
	execution::Context context{domain::Player::FIRST, source};

	CHECK(executor.execute(*activated, context));

	// 只有符合卡密的那张被检索出来
	CHECK(state::zone_of(target) == domain::Zone::HAND);
	CHECK(state::zone_of(other) == domain::Zone::DECK);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 1);
}

TEST_CASE("execution::EffectExecutor 按布尔条件决定能否发动")
{
	constexpr domain::CardCode source_code{70100030};
	constexpr domain::CardCode monster_code{70100031};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"condition": {
				"and": [
					{"call": "exists_matching", "args": {"players": ["OPPONENT"], "zones": ["MONSTER"], "min": 1}},
					{"not": {"call": "exists_matching", "args": {"players": ["SELF"], "zones": ["MONSTER"], "min": 1}}}
				]
			},
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	const auto setup = [&](const bool with_own_monster) -> bool
	{
		state::State world{};
		state::Modify modify{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& source = world.create_card(domain::Player::FIRST, source_code);
		auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);
		auto& own_monster = world.create_card(domain::Player::FIRST, monster_code);

		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

		if (with_own_monster)
		{
			modify.place(own_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		}

		execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		execution::Context context{domain::Player::FIRST, source};

		return executor.execute(*activated, context).has_value();
	};

	// 对手有怪兽、自己没有 -> 条件成立
	CHECK(setup(false));
	// 自己也有怪兽 -> `not` 分支不成立
	CHECK_FALSE(setup(true));
}

TEST_CASE("execution::EffectExecutor 按 SEGOC 顺序收集触发并结算连锁")
{
	const TempDirectory directory{"cg-interp-segoc"};
	constexpr domain::CardCode mandatory_turn_player{70200001};
	constexpr domain::CardCode mandatory_opponent{70200002};
	constexpr domain::CardCode optional_turn_player{70200003};

	write_script(directory.path(), "70200001.json", trigger_monster(R"({"call": "draw", "args": {"players": ["SELF"], "count": 1}})", false));
	write_script(directory.path(), "70200002.json", trigger_monster(R"({"call": "effect_damage", "args": {"players": ["SELF"], "amount": 100}})", false));
	write_script(directory.path(), "70200003.json", trigger_monster(R"({"call": "recover_life", "args": {"players": ["SELF"], "amount": 100}})", true));

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(
		std::array{mandatory_turn_player, mandatory_opponent, optional_turn_player}
	);
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& a = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	auto& b = world.create_card(domain::Player::SECOND, mandatory_opponent);
	auto& c = world.create_card(domain::Player::FIRST, optional_turn_player);

	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 8000);

	auto& deck_card = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	auto& deck_card_2 = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card_2, {domain::Reason::RULE});

	modify.place(a, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(b, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(c, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const execution::EventWindow window{domain::EventCode::SPECIAL_SUMMON_SUCCESS};
	SUBCASE("第一位玩家回合,按收集顺序建链")
	{
		const auto triggered = executor.collect_triggered(std::span{&window, 1}, domain::Player::FIRST);

		REQUIRE(triggered.size() == 3);
		// SEGOC:必发优先;同组内回合玩家优先
		CHECK(triggered[0].instance.card().get().code() == mandatory_turn_player);
		CHECK(triggered[1].instance.card().get().code() == mandatory_opponent);
		CHECK(triggered[2].instance.card().get().code() == optional_turn_player);

		execution::Chain chain{};
		REQUIRE(executor.build_chain(chain, triggered).has_value());
		REQUIRE(chain.size() == 3);
		CHECK(&chain[0].source().get() == &a);
		CHECK(&chain[1].source().get() == &b);
		CHECK(&chain[2].source().get() == &c);

		// 逆序结算:每个效果都生效
		CHECK(executor.resolve(chain));
		CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
		CHECK(query.life_points(domain::Player::SECOND) == 7900);
		CHECK(query.life_points(domain::Player::FIRST) == 8100);
	}
	SUBCASE("第二位玩家回合,四组齐全且同组保持收集顺序")
	{
		auto& turn_optional = world.create_card(domain::Player::SECOND, optional_turn_player);
		auto& another = world.create_card(domain::Player::FIRST, optional_turn_player);
		modify.place(turn_optional, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
		modify.place(another, domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK});

		const auto ordered = executor.collect_triggered(window, domain::Player::SECOND);
		REQUIRE(ordered.size() == 5);
		CHECK(ordered[0].instance.card() == b);
		CHECK(ordered[1].instance.card() == a);
		CHECK(ordered[2].instance.card() == turn_optional);
		CHECK(ordered[3].instance.card() == c);
		CHECK(ordered[4].instance.card() == another);
	}
}

TEST_CASE("execution::CardStateResolver 叠加静态修饰并保留印刷值")
{
	const TempDirectory directory{"cg-interp-static"};
	constexpr domain::CardCode target_code{70200010};
	constexpr domain::CardCode source_code{70200011};

	write_script(
		directory.path(),
		"70200010.json",
		R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}})"
	);
	write_script(
		directory.path(),
		"70200011.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":0,"defense":0}},"effects":[{"type":"static","apply_to":{"call":"is_code","args":{"card":{"call":"$"},"code":70200010}},"modifiers":[{"call":"add_numeric_property","args":{"property":"ATTACK","value":500}},{"call":"change_level","args":{"delta":1}},{"call":"add_attribute","args":{"attribute":"WIND"}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	const auto built = environment.library.build(std::array{target_code, source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& target = world.create_card(domain::Player::FIRST, target_code);

	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(target, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const auto& resolver = executor.state_resolver();

	// 当前值 = 原本值 + 静态修饰
	CHECK(resolver.attack(target) == 1500);
	CHECK(resolver.level(target) == 5);
	CHECK(resolver.contains_attribute(target, domain::Attribute::WIND));
	CHECK(resolver.contains_attribute(target, domain::Attribute::EARTH));

	// 原本值不受修饰影响
	CHECK(resolver.origin_attack(target) == 1000);
	CHECK(resolver.origin_level(target) == 4);
	CHECK_FALSE(resolver.origin_is_attribute(target, domain::Attribute::WIND));
	CHECK(resolver.origin_is_attribute(target, domain::Attribute::EARTH));

	// 印刷原型仍然可见
	CHECK(resolver.origin_kind(target) == domain::CardType::MONSTER);
	CHECK(resolver.contains_card_types(target, {domain::CardType::MONSTER}));
	CHECK_FALSE(resolver.contains_card_types(target, {domain::CardType::SPELL}));
	// 多个类型按"任一命中"
	CHECK(resolver.contains_card_types(target, {domain::CardType::SPELL, domain::CardType::MONSTER}));

	// 两局共享同一份静态效果定义。apply_to 内的 is_code 会再次查询有效属性。
	state::State other_world{};
	state::Modify other_modify{other_world};
	TestSelector other_selector{};
	std::mt19937_64 other_random{1234};
	execution::EffectExecutor other{other_world, other_random, other_selector.decisions, *built};
	REQUIRE(other.card_set().find_script(source_code) == executor.card_set().find_script(source_code));
	auto& other_source = other_world.create_card(domain::Player::FIRST, source_code);
	auto& other_target = other_world.create_card(domain::Player::FIRST, target_code);
	other_modify.move_to_hand(other_source, {domain::Reason::RULE});
	other_modify.place(other_target, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	const auto& other_resolver = other.state_resolver();
	CHECK(other_resolver.attack(other_target) == 1000);
	CHECK(resolver.attack(target) == 1500);
	modify.move_to_hand(source, {domain::Reason::EFFECT});
	other_modify.place(other_source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(other_resolver.attack(other_target) == 1500);
	CHECK(other_resolver.origin_attack(other_target) == 1000);
	CHECK(resolver.attack(target) == 1000);
}

TEST_CASE("execution::EffectExecutor 解放怪兽作为代价")
{
	const TempDirectory directory{"cg-interp-release"};
	constexpr domain::CardCode source_code{70200030};
	constexpr domain::CardCode material_code{70200031};
	constexpr domain::CardCode filler_code{70200032};

	write_script(
		directory.path(),
		"70200030.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"cost":[{"call":"pick_cost","args":{"players":["SELF"],"zones":["MONSTER","EXTRA_MONSTER"],"min":1,"max":1},"bind":"materials"},{"call":"release","args":{"cards":{"var":"materials"}}}],"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);
	write_script(
		directory.path(),
		"70200031.json",
		R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}})"
	);
	write_script(
		directory.path(),
		"70200032.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	const auto built = environment.library.build(std::array{source_code, material_code, filler_code});
	REQUIRE(built.has_value());

	const auto run = [&](const bool with_material) -> bool
	{
		state::State world{};
		state::Modify modify{world};
		state::Query world_query{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& source = world.create_card(domain::Player::FIRST, source_code);
		auto& material = world.create_card(domain::Player::FIRST, material_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		if (with_material)
		{
			modify.place(material, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		}

		execution::EffectExecutor executor{world, random, selector.decisions, *built};

		const auto* activated = first_activated(*executor.card_set().find_script(source_code));
		REQUIRE(activated != nullptr);

		execution::Context context{domain::Player::FIRST, source};

		const auto executed = executor.execute(*activated, context);

		if (executed)
		{
			// 素材被解放进墓地,效果抽了一张
			CHECK(state::zone_of(material) == domain::Zone::GRAVEYARD);
			CHECK(world_query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 2);
			CHECK(world_query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 0);
		}

		return executed.has_value();
	};

	// 有素材 -> 解放后抽卡
	CHECK(run(true));
	// 没有可解放的怪兽 -> 代价付不出,不发动
	CHECK_FALSE(run(false));
}

TEST_CASE("execution::EffectExecutor 收集翻转触发")
{
	const TempDirectory directory{"cg-interp-flip"};
	constexpr domain::CardCode flip_code{70200040};
	constexpr domain::CardCode filler_code{70200041};

	write_script(
		directory.path(),
		"70200040.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"EARTH","race":"ROCK","level":3,"attack":800,"defense":1200}},"effects":[{"type":"activated","activation":{"mode":"trigger","source":[{"event":"FLIP"}],"optional":true},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);
	write_script(
		directory.path(),
		"70200041.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(std::array{flip_code, filler_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& flip = world.create_card(domain::Player::FIRST, flip_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.place(flip, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_DEFENSE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const execution::EventWindow window{dsl::TriggerSource{domain::EventCode::FLIP}, flip};
	const auto triggered = executor.collect_triggered(std::span{&window, 1}, domain::Player::FIRST);

	REQUIRE(triggered.size() == 1);
	CHECK(triggered.front().instance.card().get().code() == flip_code);

	execution::Chain chain{};
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	CHECK(executor.resolve(chain));
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
}

TEST_CASE("execution::EffectExecutor B1 发动与结算按本环位置判断直接连锁")
{
	constexpr domain::CardCode protected_spell{70500052};
	constexpr domain::CardCode negator{70500053};
	constexpr domain::CardCode watcher{70500034};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{protected_spell, negator, watcher});
	REQUIRE(cards.has_value());
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& monster = world.create_card(second, negator);

	// 诱发效果在顺序确定后按实际入链顺序读取上一环
	{
		state::Modify modify{world};
		auto& source = world.create_card(first, watcher);
		constexpr domain::MonsterPlacement placement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
		modify.place(source, placement);
		modify.place(monster, placement);
		const execution::EventWindow window{domain::EventCode::EFFECT_DAMAGE, source, second, 100};
		const auto triggered = executor.collect_triggered(window, first);
		REQUIRE(triggered.size() == 2);
		execution::Chain chain{};
		REQUIRE(executor.build_chain(chain, triggered).has_value());
		REQUIRE(chain.size() == 2);
		CHECK(&chain.front().source().get() == &source);
		CHECK(&chain.back().source().get() == &monster);
		// 诱发链离开 build_chain 时不能携带指向局部容器的游标
		CHECK_FALSE(chain.back().context().has_chain());
		auto resolving = std::move(chain);
		resolving.build();
		CHECK(resolving.front().context().has_chain());
		CHECK_FALSE(resolving.front().context().has_linked_chain());
		CHECK(resolving.front().context().previous_link() == nullptr);
		CHECK(resolving.back().context().has_linked_chain());
		CHECK(resolving.back().context().previous_link() == &resolving.front());
	}

	auto& spell = world.create_card(first, protected_spell);
	execution::Chain chain{};
	chain.emplace_back(first, domain::EffectSpeed::NORMAL, spell, dsl::EffectRef{.code = protected_spell, .index = 0}, execution::Context{first, spell});
	const dsl::Expression exists{dsl::PrimitiveCall{.primitive = dsl::Primitive::CHAIN_EXISTS, .args = {}}};
	const dsl::Expression activation{dsl::PrimitiveCall{.primitive = dsl::Primitive::CHAIN_IS_CARD_ACTIVATION, .args = {}}};
	const auto check = [&](execution::Context& context, const bool has_previous, const bool card_activation) -> void
	{
		const auto previous = executor.interpreter().evaluate(exists, context);
		const auto is_card = executor.interpreter().evaluate(activation, context);
		REQUIRE(previous.has_value());
		REQUIRE(is_card.has_value());
		CHECK(std::get<execution::Boolean>(*previous) == execution::Boolean{has_previous});
		CHECK(std::get<execution::Boolean>(*is_card) == execution::Boolean{card_activation});
	};

	execution::Context response{second, monster, execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()}};
	check(response, true, true);
	constexpr dsl::EffectRef negate{.code = negator, .index = 0};
	chain.emplace_back(second, domain::EffectSpeed::QUICK, monster, negate, std::move(response));

	SUBCASE("发动保护不妨碍无效效果")
	{
		REQUIRE(executor.resolve(chain).has_value());
		CHECK_FALSE(chain.front().activation_negated());
		CHECK(chain.front().effect_negated());
	}
	SUBCASE("第三环不能越过怪兽效果响应第一环的魔法卡发动")
	{
		auto& other = world.create_card(first, negator);
		execution::Context third{first, other, execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()}};
		check(third, true, false);
		chain.emplace_back(first, domain::EffectSpeed::QUICK, other, negate, std::move(third));
		REQUIRE(executor.resolve(chain).has_value());
		check(chain[0].context(), false, false);
		check(chain[1].context(), true, true);
		check(chain[2].context(), true, false);
		CHECK_FALSE(chain[0].effect_negated());
		CHECK(chain[1].effect_negated());
	}
}

TEST_CASE("execution::Chain B1 四环连锁按发动者筛选并无效多个前置环")
{
	// 直接验证执行层的游标与下标操作,不依赖脚本前端。以时空转生筛选对方链环为例
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode code{70500053};
	constexpr dsl::EffectRef effect{.code = code, .index = 0};
	state::State world{};
	execution::Chain chain{};
	const auto append = [&](const domain::Player controller) -> void
	{
		auto& card = world.create_card(controller, code);
		chain.emplace_back(controller, domain::EffectSpeed::QUICK, card, effect, execution::Context{controller, card});
	};
	append(first);
	append(second);
	append(first);
	append(second);
	chain.build();
	const auto& context = chain.back().context();
	REQUIRE(context.previous_link() == &chain[2]);
	REQUIRE(context.previous_link(1) == &chain[1]);
	REQUIRE(context.previous_link(2) == &chain[0]);
	CHECK(context.previous_link(3) == nullptr);
	for (std::size_t offset = 0; auto* link = context.previous_link(offset); ++offset)
	{
		if (link->controller() != context.controller)
		{
			link->negate_activation();
		}
	}

	CHECK(chain[0].activation_negated());
	CHECK_FALSE(chain[1].activation_negated());
	CHECK(chain[2].activation_negated());
	CHECK_FALSE(chain[3].activation_negated());
}

TEST_CASE("execution::EffectExecutor B1 本次无效成功后才尝试破坏仍关联的来源卡")
{
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode monster{70500002};
	constexpr domain::CardCode counter{70500012};
	constexpr domain::CardCode activation_protected{70500052};
	constexpr domain::CardCode negator{70500055};
	constexpr domain::CardCode effect_protected{70500054};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, counter, activation_protected, negator, effect_protected});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	execution::Chain chain{};
	constexpr domain::MonsterPlacement placement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	constexpr domain::FieldSpellPlacement field{.position = domain::Position::FACE_UP_ATTACK};
	const auto start = [&](const domain::CardCode code) -> state::CardInstance&
	{
		auto& source = world.create_card(first, code);
		modify.place(source, code == monster ? domain::Placement{placement} : domain::Placement{field});
		chain.emplace_back(first, domain::EffectSpeed::NORMAL, source, dsl::EffectRef{.code = code, .index = 0}, execution::Context{first, source});
		return source;
	};
	const auto respond = [&](const dsl::EffectRef effect) -> void
	{
		auto& card = world.create_card(second, effect.code);
		const auto speed = effect.code == counter ? domain::EffectSpeed::COUNTER : domain::EffectSpeed::QUICK;
		chain.emplace_back(second, speed, card, effect, execution::Context{second, card});
		chain.build();
		REQUIRE(executor.resolve_link(chain.back()).has_value());
	};
	constexpr dsl::EffectRef disable{.code = negator, .index = 0};
	constexpr dsl::EffectRef negate{.code = counter, .index = 0};
	const auto events = [&]() -> const execution::PendingEventList&
	{
		return chain.back().context().pending_events;
	};

	SUBCASE("发动保护不妨碍无效效果并破坏")
	{
		const auto& source = start(activation_protected);
		respond(disable);
		CHECK_FALSE(chain.front().activation_negated());
		CHECK(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(source.move_provenance().reason.contains(domain::Reason::EFFECT));
		CHECK(source.move_provenance().reason.contains(domain::Reason::DESTROY));
		REQUIRE(events().size() == 3);
		CHECK(events()[0].code == domain::EventCode::DESTROYED);
		CHECK(events()[1].code == domain::EventCode::EFFECT_DESTROYED);
		CHECK(events()[2].code == domain::EventCode::SENT_TO_GRAVEYARD);
		for (const auto& event: events())
		{
			CHECK(event.payload.sole_card() == &source);
		}
	}
	SUBCASE("效果保护阻止无效效果和后续破坏")
	{
		const auto& source = start(effect_protected);
		respond(disable);
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::FIELD_SPELL);
		CHECK(events().empty());
		REQUIRE(executor.resolve_link(chain.front()).has_value());
		REQUIRE(chain.front().context().pending_events.size() == 1);
		CHECK(chain.front().context().pending_events.front().code == domain::EventCode::RECOVERED);
	}
	SUBCASE("效果保护不妨碍无效发动")
	{
		const auto& source = start(effect_protected);
		respond(negate);
		CHECK(chain.front().activation_negated());
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		REQUIRE(events().size() == 3);
		CHECK(events().back().code == domain::EventCode::SENT_TO_GRAVEYARD);
	}
	SUBCASE("已被无效的发动不再次破坏")
	{
		const auto& source = start(monster);
		chain.front().negate_activation();
		respond(negate);
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("已被无效的效果不再次破坏")
	{
		const auto& source = start(monster);
		chain.front().negate_effect();
		respond(disable);
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("有破坏抗性时仅无效效果")
	{
		const auto& source = start(monster);
		modify.place(world.create_card(first, effect_protected), field);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("组破坏按原因检查抗性,重复引用只处理一次")
	{
		const auto& source = start(monster);
		auto& spell = world.create_card(first, effect_protected);
		modify.place(spell, field);
		execution::Context context{second, world.create_card(second, negator)};
		constexpr dsl::BindingId targets{0};
		auto reason = domain::Reason::EFFECT;
		SUBCASE("同时破坏时先检查整组抗性,即使提供抗性的卡排在前面") {}
		SUBCASE("效果破坏的细分原因也不能绕过抗性")
		{
			reason = domain::Reason::DESTROY;
		}
		SUBCASE("战斗破坏不受效果破坏抗性影响")
		{
			reason = domain::Reason::BATTLE;
		}
		SUBCASE("战斗破坏的细分原因也记录战斗事件")
		{
			reason = domain::Reason::BATTLE_DESTROY;
		}
		const auto battle = reason == domain::Reason::BATTLE || reason == domain::Reason::BATTLE_DESTROY;
		context.frame.bindings.emplace(targets, execution::Group{state::reference_slots_type{battle ? source : spell, source}});
		dsl::ExpressionList args{};
		args.push_back(dsl::Expression{dsl::BindingRef{.id = targets}});
		args.push_back(dsl::Expression{dsl::Literal{.value = static_cast<dsl::Literal::number_type>(reason)}});
		const dsl::Expression action{dsl::PrimitiveCall{.primitive = dsl::Primitive::DESTROY, .args = std::move(args)}};
		REQUIRE(executor.interpreter().evaluate(action, context).has_value());
		REQUIRE(context.pending_events.size() == 3);
		CHECK(context.pending_events.back().code == domain::EventCode::SENT_TO_GRAVEYARD);
		if (battle)
		{
			CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
			const auto& causes = source.move_provenance().reason;
			CHECK(causes.contains(domain::Reason::BATTLE));
			CHECK(causes.contains(domain::Reason::BATTLE_DESTROY));
			CHECK_FALSE(causes.contains(domain::Reason::DESTROY));
			CHECK(context.pending_events[0].code == domain::EventCode::BATTLE_DESTROYED);
			CHECK(context.pending_events[1].code == domain::EventCode::DESTROYED);
		}
		else
		{
			CHECK(state::zone_of(spell) == domain::Zone::GRAVEYARD);
			CHECK(state::is_monster_zone(source));
			CHECK(context.pending_events[1].code == domain::EventCode::EFFECT_DESTROYED);
		}
	}
	SUBCASE("离场后重新入场的同一实例不被破坏")
	{
		auto& source = start(monster);
		modify.move_to_graveyard(source, {domain::Reason::EFFECT});
		modify.place(source, placement);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("翻成里侧仍有关联")
	{
		auto& source = start(monster);
		modify.change_position(source, domain::Position::FACE_DOWN_DEFENSE);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
	}
	SUBCASE("重新入场后受到的无效不影响之前发动的效果")
	{
		auto& source = start(monster);
		modify.move_to_hand(source, {domain::Reason::EFFECT});
		modify.place(source, placement);
		auto& draw = world.create_card(first, monster);
		modify.move_to_deck_top(draw, {domain::Reason::RULE});
		modify.add_lingering_modifier(
			{.source = source, .target = source, .primitive = dsl::Primitive::NEGATE_EFFECTS, .lifetime = dsl::StateLifetime::UNTIL_END_OF_TURN, .args = {}}
		);
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(state::zone_of(draw) == domain::Zone::HAND);
	}
	SUBCASE("干跑不改链环或场面,无前一环时报告执行错误")
	{
		const auto& source = start(monster);
		execution::Context context{second, world.create_card(second, negator)};
		const dsl::Expression action{dsl::PrimitiveCall{.primitive = dsl::Primitive::NEGATE_EFFECT_AND_DESTROY, .args = {}}};
		CHECK_FALSE(executor.interpreter().evaluate(action, context).has_value());
		context.chain = execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()};
		context.mode = execution::InvokeMode::DRY_RUN;
		CHECK(executor.interpreter().evaluate(action, context).has_value());
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(context.pending_events.empty());
	}
}

TEST_CASE("execution::EffectExecutor 无效化上一环")
{
	const TempDirectory directory{"cg-interp-negate"};
	constexpr domain::CardCode draw_code{70200050};
	constexpr domain::CardCode negate_activation_code{70200051};
	constexpr domain::CardCode negate_effect_code{70200052};
	constexpr domain::CardCode filler_code{70200053};

	write_script(
		directory.path(),
		"70200050.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);
	write_script(
		directory.path(),
		"70200051.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"negate_activation","args":{}}]}]})"
	);
	write_script(
		directory.path(),
		"70200052.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"DARK","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"negate_effect","args":{}}]}]})"
	);
	write_script(
		directory.path(),
		"70200053.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	const auto built = environment.library.build(
		std::array{draw_code, negate_activation_code, negate_effect_code, filler_code}
	);
	REQUIRE(built.has_value());

	const auto run = [&](const std::optional<domain::CardCode> negate_code) -> int
	{
		state::State world{};
		state::Modify modify{world};
		state::Query query{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& first = world.create_card(domain::Player::FIRST, draw_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		execution::EffectExecutor executor{world, random, selector.decisions, *built};

		execution::Chain chain{};
		chain.emplace_back(
			domain::Player::FIRST,
			domain::EffectSpeed::QUICK,
			first,
			dsl::EffectRef{.code = draw_code, .index = 0},
			execution::Context{domain::Player::FIRST, first}
		);

		if (negate_code.has_value())
		{
			auto& negator = world.create_card(domain::Player::SECOND, *negate_code);
			modify.place(negator, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

			chain.emplace_back(
				domain::Player::SECOND,
				domain::EffectSpeed::QUICK,
				negator,
				dsl::EffectRef{.code = *negate_code, .index = 0},
				execution::Context{domain::Player::SECOND, negator}
			);
		}

		CHECK(executor.resolve(chain));

		return static_cast<int>(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND));
	};

	// 对照:没有无效化时抽卡生效
	CHECK(run(std::nullopt) == 1);
	// 发动无效 / 效果无效都不产生效果
	CHECK(run(negate_activation_code) == 0);
	CHECK(run(negate_effect_code) == 0);
}

TEST_CASE("execution::EffectExecutor 按事件玩家/触发玩家选取对象")
{
	const TempDirectory directory{"cg-interp-players"};
	constexpr domain::CardCode source_code{70200060};
	constexpr domain::CardCode monster_code{70200061};

	write_script(
		directory.path(),
		"70200060.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"effect_damage","args":{"players":["EVENT_PLAYER"],"amount":300}}]}]})"
	);
	write_script(
		directory.path(),
		"70200061.json",
		R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(std::array{source_code, monster_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 8000);

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const auto* activated = first_activated(*executor.card_set().find_script(source_code));
	REQUIRE(activated != nullptr);

	// 事件玩家 = 事件窗口记录的玩家(SECOND)
	const execution::EventWindow window{dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS}, opponent_monster, domain::Player::SECOND,};
	execution::Context context{domain::Player::FIRST, source, window};

	CHECK(executor.execute(*activated, context));
	CHECK(query.life_points(domain::Player::SECOND) == 7700);
	CHECK(query.life_points(domain::Player::FIRST) == 8000);
}

TEST_CASE("execution::EffectExecutor 比较两个组")
{
	constexpr domain::CardCode source_code{70200070};
	constexpr domain::CardCode filler_code{70200071};

	const auto make = [](const std::string_view lhs_zones, const std::string_view rhs_zones) -> std::string
	{
		return std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"condition":{{"eq":[{{"call":"find_cards","args":{{"players":["SELF"],"zones":{}}}}},{{"call":"find_cards","args":{{"players":["SELF"],"zones":{}}}}}]}},"effect":[{{"call":"draw","args":{{"players":["SELF"],"count":1}}}}]}}]}})",
			lhs_zones,
			rhs_zones
		);
	};

	const auto run = [&](const std::string& text) -> bool
	{
		const auto script = read_inline_script(source_code, text);
		REQUIRE(script.has_value());
		const auto* activated = first_activated(*script);
		REQUIRE(activated != nullptr);

		state::State world{};
		state::Modify modify{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& source = world.create_card(domain::Player::FIRST, source_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		execution::Context context{domain::Player::FIRST, source};

		return executor.execute(*activated, context).has_value();
	};

	// 同一区域两次查询 -> 两个组相同
	CHECK(run(make(R"(["DECK"])", R"(["DECK"])")));
	// 卡组与墓地 -> 组不同
	CHECK_FALSE(run(make(R"(["DECK"])", R"(["GRAVEYARD"])")));
}

TEST_CASE("execution::EffectExecutor 条件不成立时判定为不可行且不改状态")
{
	constexpr domain::CardCode source_code{70300001};
	constexpr domain::CardCode filler_code{70300002};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"condition": {"call": "exists_matching", "args": {"players": ["OPPONENT"], "zones": ["MONSTER"], "min": 1}},
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	const auto check = executor.can_activate(*activated, context);
	CHECK(check.rejected());
	CHECK(check.reason == domain::RejectReason::CANNOT_ACTIVATE);

	// 判定期间零副作用
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 1);
	CHECK_FALSE(executor.execute(*activated, context).has_value());
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
}

TEST_CASE("execution::EffectExecutor 后续代价付不出时前面的代价不落地")
{
	constexpr domain::CardCode source_code{70300010};
	constexpr domain::CardCode fodder_code{70300011};
	constexpr domain::CardCode filler_code{70300012};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"cost": [
				{"call": "pick_cost", "args": {"players": ["SELF"], "zones": ["HAND"], "min": 1, "max": 1, "filter": {"call": "is_code", "args": {"card": {"call": "$"}, "code": 70300011}}}, "bind": "fodder"},
				{"call": "discard", "args": {"cards": {"var": "fodder"}}},
				{"call": "pick_cost", "args": {"players": ["SELF"], "zones": ["MONSTER"], "min": 1, "max": 1}, "bind": "materials"},
				{"call": "release", "args": {"cards": {"var": "materials"}}}
			],
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& fodder = world.create_card(domain::Player::FIRST, fodder_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(fodder, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	// 场上没有可解放的怪兽 -> 整段代价不可支付
	const auto check = executor.can_activate(*activated, context);
	CHECK(check.rejected());
	CHECK(check.reason == domain::RejectReason::CANNOT_ACTIVATE);

	// 第一条代价(丢弃)不得落地
	CHECK(state::zone_of(fodder) == domain::Zone::HAND);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);

	// 真实执行同样不留脏状态
	CHECK_FALSE(executor.execute(*activated, context).has_value());
	CHECK(state::zone_of(fodder) == domain::Zone::HAND);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
}

TEST_CASE("execution::EffectExecutor 判定能识别付不出的代价")
{
	constexpr domain::CardCode source_code{70300030};
	constexpr domain::CardCode filler_code{70300031};

	// 代价是8000生命值:干跑必须真的看生命值,而不是"反正不执行"就放过
	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"cost": [{"call": "pay_life", "args": {"amount": 8000}}],
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	// 付不出:否决,且不动生命值
	modify.set_life_points(domain::Player::FIRST, 3000);

	const auto rejected = executor.can_activate(*activated, context);
	CHECK(rejected.rejected());
	CHECK(rejected.reason == domain::RejectReason::CANNOT_ACTIVATE);
	CHECK(query.life_points(domain::Player::FIRST) == 3000);

	// 付得出:可行,且判定本身不扣血
	modify.set_life_points(domain::Player::FIRST, 8000);

	CHECK(executor.can_activate(*activated, context).feasible());
	CHECK(query.life_points(domain::Player::FIRST) == 8000);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
}

TEST_CASE("execution::EffectExecutor 对象选不出来时不支付代价")
{
	constexpr domain::CardCode source_code{70300020};
	constexpr domain::CardCode fodder_code{70300021};
	constexpr domain::CardCode monster_code{70300022};
	constexpr domain::CardCode filler_code{70300023};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"cost": [
				{"call": "pick_cost", "args": {"players": ["SELF"], "zones": ["HAND"], "min": 1, "max": 1, "filter": {"call": "is_code", "args": {"card": {"call": "$"}, "code": 70300021}}}, "bind": "fodder"},
				{"call": "discard", "args": {"cards": {"var": "fodder"}}}
			],
			"target": [
				{"call": "pick_target", "args": {"players": ["OPPONENT"], "zones": ["MONSTER"], "min": 1, "max": 1}, "bind": "target"}
			],
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	const auto run = [&](const bool with_opponent_monster) -> std::tuple<bool, int, int>
	{
		state::State world{};
		state::Modify modify{world};
		state::Query query{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& source = world.create_card(domain::Player::FIRST, source_code);
		auto& fodder = world.create_card(domain::Player::FIRST, fodder_code);
		auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.move_to_hand(fodder, {domain::Reason::RULE});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		if (with_opponent_monster)
		{
			modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		}

		execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		execution::Context context{domain::Player::FIRST, source};

		const auto check = executor.can_activate(*activated, context);
		const auto executed = executor.execute(*activated, context);

		return
		{
				!check.rejected() && executed,
				static_cast<int>(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD)),
				static_cast<int>(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND)),
		};
	};

	// 没有目标:判定为不可行(理由 = 目标非法),代价未支付
	{
		const auto [ok, graveyard, hand] = run(false);
		CHECK_FALSE(ok);
		CHECK(graveyard == 0);
		CHECK(hand == 2);
	}

	// 有目标:可发动,代价支付、抽卡生效
	{
		const auto [ok, graveyard, hand] = run(true);
		CHECK(ok);
		CHECK(graveyard == 1);
		CHECK(hand == 2);
	}
}

TEST_CASE("execution::EffectExecutor 判定不消耗玩家决策")
{
	constexpr domain::CardCode source_code{70300030};
	constexpr domain::CardCode fodder_code{70300031};
	constexpr domain::CardCode filler_code{70300032};

	constexpr auto text = R"({
		"identity": {"spell": {"tags": ["NORMAL"]}},
		"effects": [{
			"type": "activated",
			"activation": {"mode": "activation"},
			"cost": [
				{"call": "pick_cost", "args": {"players": ["SELF"], "zones": ["HAND"], "min": 1, "max": 1, "filter": {"call": "is_code", "args": {"card": {"call": "$"}, "code": 70300031}}}, "bind": "fodder"},
				{"call": "discard", "args": {"cards": {"var": "fodder"}}}
			],
			"effect": [{"call": "draw", "args": {"players": ["SELF"], "count": 1}}]
		}]
	})";

	const auto script = read_inline_script(source_code, text);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& fodder = world.create_card(domain::Player::FIRST, fodder_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(fodder, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, source};

	// 干跑:不碰选择器
	CHECK(executor.can_activate(*activated, context).feasible());
	CHECK(selector.calls == 0);

	// 真实执行:才询问玩家
	CHECK(executor.execute(*activated, context));
	CHECK(selector.calls > 0);
}

TEST_CASE("execution::EffectExecutor B2 死者转生须先有墓地怪兽,支付后可选刚舍弃的怪兽")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode spell{74848038};
	constexpr domain::CardCode monster{70500001};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell, monster});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	auto& source = world.create_card(player, spell);
	auto& discarded = world.create_card(player, monster);
	modify.place(source, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_hand(discarded, {domain::Reason::RULE});
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	const auto* script = executor.card_set().find_script(spell);
	REQUIRE(script != nullptr);
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	execution::Context context{player, source};
	const auto empty = world.hash();
	CHECK(executor.can_activate(*activated, context).rejected());
	CHECK_FALSE(executor.activate(*activated, context));
	CHECK(selector.calls == 0);
	CHECK(world.hash() == empty);

	auto& original = world.create_card(player, monster);
	modify.move_to_graveyard(original, {domain::Reason::RULE});
	const auto before = world.hash();
	REQUIRE(executor.can_activate(*activated, context).feasible());
	CHECK(world.hash() == before);
	CHECK(selector.calls == 0);
	SUBCASE("回收原有怪兽") {}
	SUBCASE("回收刚舍弃的怪兽")
	{
		selector.select_last_on_call = 2;
	}
	REQUIRE(executor.execute(*activated, context).has_value());
	CHECK(selector.calls == 2);
	CHECK(state::zone_of(original) == (selector.select_last_on_call ? domain::Zone::GRAVEYARD : domain::Zone::HAND));
	CHECK(state::zone_of(discarded) == (selector.select_last_on_call ? domain::Zone::HAND : domain::Zone::GRAVEYARD));
}

TEST_CASE("execution::EffectExecutor B2 死者への手向け可舍弃同名手牌,不能舍弃发动卡本身")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode spell{79759861};
	constexpr domain::CardCode monster{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{spell, monster});
	REQUIRE(cards.has_value());
	const auto* script = cards->find_script(spell);
	REQUIRE(script != nullptr);
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, spell);
	auto& target = world.create_card(player, monster);
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.place(target, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	execution::Context context{player, source};
	CHECK(executor.can_activate(*activated, context).rejected());
	auto& other = world.create_card(player, spell);
	modify.move_to_hand(other, {domain::Reason::RULE});
	REQUIRE(executor.can_activate(*activated, context).feasible());
	CHECK(selector.calls == 0);
	modify.place(source, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	REQUIRE(executor.execute(*activated, context).has_value());
	CHECK(other.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(target.move_provenance().reason.contains(domain::Reason::DESTROY));
}

TEST_CASE("execution::EffectExecutor B2 雷破不能以正在发动的自身为对象")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{4178474};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	const auto* script = cards->find_script(code);
	REQUIRE(script != nullptr);
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	auto& source = world.create_card(player, code);
	modify.place(source, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE});
	modify.move_to_hand(world.create_card(player, code), {domain::Reason::RULE});
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{player, source};
	const auto before = world.hash();
	CHECK(executor.can_activate(*activated, context).rejected());
	CHECK(world.hash() == before);
	CHECK(selector.calls == 0);
	auto& other = world.create_card(player, code);
	modify.place(other, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE});
	CHECK(executor.can_activate(*activated, context).feasible());
	modify.face_up(source, code);
	REQUIRE(executor.execute(*activated, context).has_value());
	CHECK(state::zone_of(source) == domain::Zone::SPELL_TRAP);
	CHECK(state::zone_of(other) == domain::Zone::GRAVEYARD);
}

TEST_CASE("execution::EffectExecutor B2 月之书的唯一对象离场又返回时正常结束处理")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode book{14087893};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{book, dragon});
	REQUIRE(cards.has_value());
	const auto* script = cards->find_script(book);
	REQUIRE(script != nullptr);
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, book);
	auto& target = world.create_card(player, dragon);
	modify.place(source, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	constexpr domain::MonsterPlacement original{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	modify.place(target, original);
	execution::Context context{player, source};
	REQUIRE(executor.activate(*activated, context));
	SUBCASE("仍在场上")
	{
		REQUIRE(executor.resolve_effect(*activated, context).has_value());
		CHECK(state::is_face_down(target));
		REQUIRE(context.pending_events.size() == 1);
		CHECK(context.pending_events.front().code == domain::EventCode::POSITION_CHANGED);
		CHECK(context.pending_events.front().payload.sole_card() == &target);
	}
	SUBCASE("处理前已变为里侧守备,不重复产生表示形式变更事件")
	{
		modify.change_position(target, domain::Position::FACE_DOWN_DEFENSE);
		REQUIRE(executor.resolve_effect(*activated, context).has_value());
		CHECK(context.pending_events.empty());
	}
	SUBCASE("回到原位置")
	{
		modify.move_to_hand(target, {domain::Reason::EFFECT});
		modify.place(target, original);
		REQUIRE(executor.resolve_effect(*activated, context).has_value());
		CHECK_FALSE(state::is_face_down(target));
	}
	CHECK(selector.calls == 1);
}

TEST_CASE("execution::EffectExecutor B2 双龙卷逐张检查对象关联")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{43898403};
	constexpr dsl::EffectRef effect{.code = code, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, code);
	auto& cost = world.create_card(player, code);
	auto& first = world.create_card(player, code);
	auto& second = world.create_card(player, code);
	modify.move_to_hand(cost, {domain::Reason::RULE});
	modify.place(source, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	constexpr domain::SpellTrapPlacement original{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE};
	modify.place(first, original);
	modify.place(second, domain::SpellTrapPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_DOWN_DEFENSE});
	execution::Chain chain{};
	execution::ChainLink link{player, domain::EffectSpeed::QUICK, source, effect, {player, source}};
	const auto before = world.hash();
	REQUIRE(executor.can_activate(*activated, link.context()).feasible());
	CHECK(world.hash() == before);
	auto both_left = false;
	SUBCASE("第一张离场后回到原位置") {}
	SUBCASE("两个对象都离场")
	{
		both_left = true;
	}
	selector.select_max_on_call = 2;
	REQUIRE(executor.commit_link(chain, std::move(link)).feasible());
	CHECK(selector.calls == 2);
	modify.move_to_hand(first, {domain::Reason::EFFECT});
	modify.place(first, original);
	if (both_left)
	{
		modify.move_to_hand(second, {domain::Reason::EFFECT});
	}
	REQUIRE(executor.resolve(chain).has_value());
	CHECK(state::zone_of(cost) == domain::Zone::GRAVEYARD);
	CHECK(cost.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(cost.move_provenance().reason.contains(domain::Reason::DISCARD));
	CHECK(state::zone_of(first) == domain::Zone::SPELL_TRAP);
	CHECK(state::zone_of(second) == (both_left ? domain::Zone::HAND : domain::Zone::GRAVEYARD));
}

TEST_CASE("execution::EffectExecutor C1 神之宣告的召唤无效、破坏与送墓各登记一次")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, dragon});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& monster = world.create_card(domain::Player::FIRST, dragon);
	auto& trap = world.create_card(domain::Player::SECOND, judgment);
	modify.place(monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	// 直接结算已成立的链环,不包含连锁结束后神之宣告自身的规则送墓
	const execution::EventWindow declared{domain::EventCode::NORMAL_SUMMON_DECLARED, monster};
	execution::Chain chain{};
	chain.emplace_back(trap.controller(), domain::EffectSpeed::COUNTER, trap, dsl::EffectRef{.code = judgment, .index = 0}, execution::Context{trap.controller(), trap, declared});
	REQUIRE(executor.resolve(chain).has_value());
	const auto& context = chain.front().context();
	CHECK(context.pending_actions.empty());
	constexpr std::array expected
	{
			domain::EventCode::NORMAL_SUMMON_NEGATED,
			domain::EventCode::DESTROYED,
			domain::EventCode::EFFECT_DESTROYED,
			domain::EventCode::SENT_TO_GRAVEYARD,
	};
	CHECK(std::ranges::equal(context.pending_events, expected, {}, &execution::PendingEvent::code));
	for (const auto& event: context.pending_events)
	{
		CHECK(event.payload.sole_card() == &monster);
	}
}

TEST_CASE("execution::EffectExecutor C4 白色灵龙按建链顺序解放,按结算顺序特殊召唤")
{
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode dragon{89631139};
	constexpr dsl::EffectRef effect{.code = spirit, .index = 1};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{spirit, dragon});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto& activated = std::get<dsl::ActivatedEffect>(definition->body);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	execution::Chain chain{};
	state::reference_slots_type sources{};
	state::reference_slots_type summoned{};
	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		auto& source = world.create_card(player, spirit);
		auto& target = world.create_card(player, dragon);
		modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.move_to_hand(target, {domain::Reason::RULE});
		sources.emplace_back(source);
		summoned.emplace_back(target);
	}
	// 第一只灵龙解放后,对方场上仍有怪兽,第二只灵龙也能发动
	modify.place(world.create_card(domain::Player::FIRST, dragon), domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	for (const auto source: sources)
	{
		const auto player = source.get().controller();
		execution::ChainLink link{player, domain::EffectSpeed::QUICK, source, effect, {player, source}};
		REQUIRE(executor.can_activate(activated, link.context()).feasible());
		REQUIRE(executor.commit_link(chain, std::move(link)).feasible());
	}
	REQUIRE(executor.resolve(chain).has_value());
	const auto windows = chain.collect_event_windows();
	REQUIRE(windows.size() == 6);
	for (const auto index: {0uz, 1uz})
	{
		const auto& release = windows[index * 2];
		const auto& sent = windows[index * 2 + 1];
		CHECK(release.source == dsl::TriggerSource{domain::EventCode::RELEASED});
		CHECK(sent.source == dsl::TriggerSource{domain::EventCode::SENT_TO_GRAVEYARD});
		CHECK(release.payload.sole_card() == &sources[index].get());
		CHECK(sent.payload.sole_card() == &sources[index].get());
		CHECK(release.chain_link == index + 1);
		CHECK(sent.chain_link == index + 1);
		CHECK_FALSE(release.current);
		CHECK_FALSE(sent.current);
		CHECK_FALSE(release.same_batch);
		CHECK(sent.same_batch);
		const auto& success = windows[5 - index];
		CHECK(success.source == dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS});
		CHECK(success.payload.sole_card() == &summoned[index].get());
		CHECK(success.chain_link == index + 1);
		CHECK(success.current == (index == 0));
	}
}

TEST_CASE("execution::DSL C4 连接词只能标在动作上")
{
	constexpr domain::CardCode code{70100006};
	constexpr std::array<std::string_view, 4> statements
	{
			R"({"guard":true})",
			R"({"if":true,"then":[]})",
			R"({"foreach":{"call":"event_cards"},"as":"card","do":[]})",
			R"({"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":1,"max":1}})",
	};
	for (const auto statement: statements)
	{
		CAPTURE(statement);
		auto script = read_inline_script(code, trigger_monster(statement, false));
		REQUIRE(script.has_value());

		// 直接修改已通过校验的 DSL,验证选卡限制也适用于其他前端
		auto& activated = std::get<dsl::ActivatedEffect>(script->effects.front().body);
		if (auto* selection = std::get_if<dsl::ActionCall>(&activated.effect.front()))
		{
			selection->conjunction = dsl::Conjunction::THEN;
			const auto error = content::validate_script(inline_environment.vocabulary, *script, "<direct>");
			REQUIRE(error.has_value());
			CHECK(error->path.ends_with(".conjunction"));
		}

		auto invalid = nlohmann::json::parse(statement);
		invalid["conjunction"] = "THEN";
		CHECK_FALSE(read_inline_script(code, trigger_monster(invalid.dump(), false)).has_value());
	}
}

TEST_CASE("execution::EffectExecutor C4 同环的同时处理、后续处理与空分支")
{
	constexpr domain::CardCode watcher{70500060};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{watcher});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, watcher);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_deck_top(world.create_card(player, watcher), {domain::Reason::RULE});
	modify.move_to_deck_top(world.create_card(player, watcher), {domain::Reason::RULE});

	std::string body{R"({"call":"draw","args":{"players":["SELF"],"count":1}},)"};
	bool current = true;
	bool second_draw = false;
	bool increased = false;
	SUBCASE("同时处理的两条记录只触发一次")
	{
		body += R"({"conjunction":"ALSO","call":"draw","args":{"players":["SELF"],"count":1}})";
		second_draw = true;
	}
	SUBCASE("先后抽卡分别触发场合,只有后一次可选发时")
	{
		body += R"({"conjunction":"ALSO_AFTER_THAT","call":"draw","args":{"players":["SELF"],"count":1}})";
		second_draw = true;
		current = false;
	}
	SUBCASE("后续处理没有卡片事件也会错过抽卡时点")
	{
		body += R"({"conjunction":"THEN","call":"grant_numeric_property","args":{
			"cards":{"call":"find_cards","args":{"players":["SELF"],"zones":["MONSTER"]}},
			"property":"ATTACK","amount":1000,"lifetime":"UNTIL_END_OF_TURN"}})";
		current = false;
		increased = true;
	}
	SUBCASE("没有执行的分支不截断时点")
	{
		body += R"({"if":false,"then":[{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}]})";
	}
	SUBCASE("进入分支后只做判断并提前返回,仍保留抽卡时点")
	{
		body += R"({"if":true,"then":[{"guard":false},{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}]})";
	}
	SUBCASE("选到空组时不执行循环内的后续动作")
	{
		body += R"(
			{"call":"pick_resolution","args":{"players":["SELF"],"zones":["GRAVEYARD"],"min":1,"max":1},"bind":"selected"},
			{"foreach":{"var":"selected"},"as":"card","do":[
				{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}
			]})";
	}
	SUBCASE("执行到嵌套分支里的动作时才划分时点")
	{
		body += R"({"if":true,"then":[
			{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"card","do":[
				{"conjunction":"THEN","call":"draw","args":{"players":["SELF"],"count":1}}
			]}
		]})";
		second_draw = true;
		current = false;
	}
	const auto script = read_inline_script(watcher, trigger_monster(body, false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	execution::Context context{player, source};
	REQUIRE(executor.resolve_effect(*activated, context).has_value());
	CHECK(executor.state_resolver().attack(source) == (increased ? 2000 : 1000));
	const execution::EventWindowList windows{context.pending_events.begin(), context.pending_events.end()};
	REQUIRE(windows.size() == (second_draw ? 2 : 1));
	CHECK(windows.front().current == current);
	if (second_draw)
	{
		CHECK(windows.back().current);
		CHECK(windows.back().same_batch == current);
	}
	const auto triggers = executor.collect_triggered(windows, player);
	CHECK(triggers.size() == (increased ? 1 : second_draw && !current ? 3 : 2));
}

TEST_CASE("execution::EffectExecutor B4 白色灵龙解放自身后仍能被无效发动,回到原位也不再被破坏")
{
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode blue_eyes{89631139};
	constexpr domain::CardCode counter{70500012};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{spirit, blue_eyes, counter});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	constexpr domain::MonsterPlacement slot{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	auto& source = world.create_card(first, spirit);
	auto& summon = world.create_card(first, blue_eyes);
	auto& trap = world.create_card(second, counter);
	modify.place(source, slot);
	modify.place(world.create_card(second, blue_eyes), slot);
	modify.move_to_hand(summon, {domain::Reason::RULE});
	modify.place(trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	constexpr dsl::EffectRef effect{.code = spirit, .index = 1};
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto& activated = std::get<dsl::ActivatedEffect>(definition->body);
	execution::Chain chain{};
	execution::ChainLink link{first, domain::EffectSpeed::QUICK, source, effect, execution::Context{first, source}};
	REQUIRE(executor.can_activate(activated, link.context()).feasible());
	REQUIRE(executor.commit_link(chain, std::move(link)).feasible());
	REQUIRE(state::zone_of(source) == domain::Zone::GRAVEYARD);
	CHECK(source.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(source.move_provenance().reason.contains(domain::Reason::RELEASE));
	chain.emplace_back(second, domain::EffectSpeed::COUNTER, trap, dsl::EffectRef{.code = counter, .index = 0}, execution::Context{second, trap});
	// 直接设置结算前的区域,只检查原链环的关联,不模拟额外的连锁手续
	SUBCASE("来源仍在墓地") {}
	SUBCASE("同一实例已回到原位")
	{
		modify.place(source, slot);
	}
	const auto zone = state::zone_of(source);
	REQUIRE(executor.resolve(chain).has_value());
	CHECK(chain.front().activation_negated());
	CHECK(chain.back().context().pending_events.empty());
	// 发动无效也不撤销解放,这两条记录仍来自第一环支付的代价
	const auto windows = chain.collect_event_windows();
	REQUIRE(windows.size() == 2);
	for (const auto& window: windows)
	{
		CHECK(window.chain_link == 1);
		CHECK_FALSE(window.current);
		CHECK(window.payload.sole_card() == &source);
	}
	CHECK(state::zone_of(source) == zone);
	CHECK(state::zone_of(summon) == domain::Zone::HAND);
}

TEST_CASE("execution::EffectExecutor B2 同名诱发在前一环成立后即消耗共享次数")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& first = world.create_card(player, code);
	auto& second = world.create_card(player, code);
	modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(second, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	const execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, second};
	const auto triggered = executor.collect_triggered(window, player);
	REQUIRE(triggered.size() == 2);
	execution::Chain chain{};
	auto returned = false;
	SUBCASE("按顺序检查共享次数") {}
	SUBCASE("排序后第一张离场又回到原处")
	{
		returned = true;
		modify.move_to_hand(first, {domain::Reason::EFFECT});
		modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	}
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	REQUIRE(chain.size() == 1);
	CHECK(chain.front().source() == (returned ? second : first));
	CHECK(executor.collect_triggered(window, player).empty());
}

TEST_CASE("execution::EffectExecutor B2 确认或撤回已入链的表侧次数")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	const execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, source};
	execution::Chain chain{};
	REQUIRE(executor.build_chain(chain, executor.collect_triggered(window, player)).has_value());
	REQUIRE(chain.size() == 1);
	REQUIRE(source.effect_uses().size() == 2);
	CHECK(std::ranges::count(source.effect_uses(), 1, &state::EffectUse::pending) == 1);
	auto revoked = false;
	auto failed = false;
	SUBCASE("发动无效撤回两种次数")
	{
		chain.front().negate_activation();
		revoked = true;
	}
	SUBCASE("仅效果无效保留发动次数")
	{
		chain.front().negate_effect();
	}
	SUBCASE("后环引用错误,结束待确认状态并保留已成立的次数")
	{
		chain.emplace_back(player, domain::EffectSpeed::NORMAL, source, dsl::EffectRef{.code = code, .index = 99}, execution::Context{player, source});
		failed = true;
	}
	CHECK(executor.resolve(chain).has_value() == !failed);
	for (const auto& use: source.effect_uses())
	{
		CHECK(use.pending == 0);
		CHECK(use.count == (revoked ? 0 : 1));
	}
}

TEST_CASE("execution::EffectExecutor B2 错误效果引用不能作为合法空处理")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	state::State world{};
	auto& source = world.create_card(player, code);
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::ChainLink link{player, domain::EffectSpeed::NORMAL, source, {.code = code, .index = 99}, {player, source}};
	CHECK_FALSE(executor.resolve_link(link).has_value());
}

TEST_CASE("execution::EffectExecutor 次数用尽的诱发效果不再触发")
{
	constexpr domain::CardCode source_code{70300050};
	// 卡定义放在 tests-new/cards,与 flow 测试共用同一份
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.move_to_graveyard(source, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(!script->effects.empty());
	const auto& effect = script->effects.front();

	const execution::EventWindow window{domain::EventCode::SENT_TO_GRAVEYARD, source};

	// 还没用过:可以触发
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).size() == 1);

	// 记一次使用后:次数已到上限,不再触发
	modify.record_use(state::CardRelation{source}, domain::Player::FIRST, effect);
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).empty());

	// 撤回后又能触发(发动被无效时回滚)
	modify.finish_use(source, domain::Player::FIRST, effect, true);
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).size() == 1);
}

TEST_CASE("execution::ENV 两份脚本声明同一玩家状态,只在当前对局生效")
{
	const TempDirectory directory{"cg-env-player-state"};
	write_script(directory.path(),
	             "6204.json",
	             R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"states":{"player_guard":{"scope":"PLAYER","lifetime":"UNTIL_END_OF_TURN"}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},
			"condition":{"eq":[{"call":"player_state","args":{"player":"SELF","key":"player_guard"}},1]},"effect":[]}]
	})");
	constexpr domain::CardCode writer{70300061};
	constexpr domain::CardCode reader{6204};
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{writer, reader});
	REQUIRE(cards.has_value());
	const auto* setter = first_activated(*cards->find_script(writer));
	const auto* check = first_activated(*cards->find_script(reader));
	REQUIRE(setter != nullptr);
	REQUIRE(check != nullptr);
	constexpr auto player = domain::Player::FIRST;
	for (const auto write: {true, false})
	{
		state::State world{};
		TestSelector selector{};
		std::mt19937_64 random{1234};
		execution::EffectExecutor executor{world, random, selector.decisions, *cards};
		if (write)
		{
			execution::Context context{player, world.create_card(player, writer)};
			REQUIRE(executor.execute(*setter, context).has_value());
		}
		execution::Context context{player, world.create_card(player, reader)};
		const auto result = executor.interpreter().evaluate(*check->condition, context);
		REQUIRE(result.has_value());
		CHECK(static_cast<bool>(std::get<execution::Boolean>(*result)) == write);
	}
}

TEST_CASE("execution::ENV 卡片库释放后卡集仍借用原词汇表并能读写状态")
{
	constexpr domain::CardCode code{70300061};
	const content::Vocabulary vocabulary{};
	const auto cards = [&]
	{
		content::CardLibrary library{vocabulary};
		for (const auto& root: library.roots())
		{
			library.remove_root(root);
		}
		library.add_root(CG_TEST_CARDS_DIR);
		return library.build(std::array{code});
	}();
	REQUIRE(cards.has_value());
	REQUIRE(&cards->vocabulary() == &vocabulary);
	const auto* script = cards->find_script(code);
	REQUIRE(script != nullptr);
	const auto* setter = first_activated(*script);
	REQUIRE(setter != nullptr);

	constexpr auto player = domain::Player::FIRST;
	state::State world{};
	TestSelector selector{};
	std::mt19937_64 random{1234};
	execution::EffectExecutor executor{world, random, selector.decisions, *cards};
	execution::Context context{player, world.create_card(player, code)};
	REQUIRE(executor.execute(*setter, context).has_value());
	CHECK(state::Query{world}.player_state(player, dsl::StateKey::of("player_guard")) == 1);
}

TEST_CASE("execution::ENV 另一线程复用缓存脚本并按本局声明写入状态")
{
	constexpr domain::CardCode owner{70300061};
	constexpr domain::CardCode other{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto first = environment.library.build(std::array{owner});
	REQUIRE(first.has_value());
	auto success = false;
	std::jthread worker{[&]
	{
		const auto cards = environment.library.build(std::array{other, owner});
		if (!cards || cards->find_script(owner) != first->find_script(owner))
		{
			return;
		}
		const auto* setter = first_activated(*cards->find_script(owner));
		if (!setter)
		{
			return;
		}
		state::State world{};
		TestSelector selector{};
		std::mt19937_64 random{1234};
		execution::EffectExecutor executor{world, random, selector.decisions, *cards};
		constexpr auto player = domain::Player::FIRST;
		execution::Context context{player, world.create_card(player, owner)};
		const state::Query query{world};
		success = executor.execute(*setter, context).has_value() && query.player_state(player, dsl::StateKey::of("player_guard")) == 1;
	}};
	worker.join();
	CHECK(success);
	CHECK(first->states().declaration_of(dsl::StateKey::of("guard_active")) == nullptr);
}

TEST_CASE("execution::EffectExecutor 脚本私有状态:写入可读,按寿命清点")
{
	constexpr domain::CardCode source_code{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& other = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_deck_top(other, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 2);

	const auto* setter = std::get_if<dsl::ActivatedEffect>(&script->effects[0].body);
	const auto* reader = std::get_if<dsl::ActivatedEffect>(&script->effects[1].body);
	REQUIRE(setter != nullptr);
	REQUIRE(reader != nullptr);

	const auto guard_key = dsl::StateKey::of("guard_active");
	const auto marked_key = dsl::StateKey::of("marked_card");
	REQUIRE(guard_key.valid());
	REQUIRE(marked_key.valid());

	execution::Context context{domain::Player::FIRST, source};

	// 还没写:读 0、没有键、条件不成立
	CHECK(query.state(source, guard_key) == 0);
	CHECK_FALSE(query.has_state(source, marked_key));
	CHECK_FALSE(executor.can_activate(*reader, context).feasible());

	// 写入(干跑不落地)
	REQUIRE(executor.activate(*reader, context) == false);
	CHECK_FALSE(query.has_state(source, guard_key));

	REQUIRE(executor.execute(*setter, context));
	CHECK(query.state(source, guard_key) == 1);
	CHECK(query.has_state(source, marked_key));

	// "这个标记是关于哪张卡的":比实例身份,不是比卡密
	CHECK(query.state_card(source, marked_key, source));
	CHECK_FALSE(query.state_card(source, marked_key, other));

	// 条件现在成立
	CHECK(executor.can_activate(*reader, context).feasible());

	// 指纹覆盖状态
	const auto before = world.hash();
	modify.set_state(source, guard_key, dsl::StateLifetime::UNTIL_END_OF_TURN, 2);
	CHECK(world.hash() != before);

	// 回合结束:UNTIL_END_OF_TURN 消失,STANDARD 还在
	modify.clear_turn_flags();
	CHECK_FALSE(query.has_state(source, guard_key));
	CHECK(query.has_state(source, marked_key));

	// 离场:STANDARD 消失
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	CHECK_FALSE(query.has_state(source, marked_key));
}

TEST_CASE("state::Modify FACE_UP_ONLY 状态只在离场或翻里侧时失效")
{
	constexpr domain::CardCode source_code{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};

	auto& card = world.create_card(domain::Player::FIRST, source_code);
	modify.place(card, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	const auto key = dsl::StateKey::of("marked_card");
	REQUIRE(key.valid());

	modify.set_state(card, key, dsl::StateLifetime::FACE_UP_ONLY, 1);
	REQUIRE(query.has_state(card, key));

	// 表侧 -> 表侧(攻/守变更):不该失效
	modify.change_position(card, domain::Position::FACE_UP_DEFENSE);
	CHECK(query.has_state(card, key));

	// 表侧 -> 里侧:失效
	modify.change_position(card, domain::Position::FACE_DOWN_DEFENSE);
	CHECK_FALSE(query.has_state(card, key));

	// 再写上,离场:失效
	modify.set_state(card, key, dsl::StateLifetime::FACE_UP_ONLY, 1);
	REQUIRE(query.has_state(card, key));
	modify.move_to_graveyard(card, {domain::Reason::RULE});
	CHECK_FALSE(query.has_state(card, key));
}

TEST_CASE("execution::EffectExecutor 玩家级脚本状态:写入可读,回合结束清除")
{
	constexpr domain::CardCode source_code{70300061};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 2);

	const auto* setter = std::get_if<dsl::ActivatedEffect>(&script->effects[0].body);
	const auto* reader = std::get_if<dsl::ActivatedEffect>(&script->effects[1].body);
	REQUIRE(setter != nullptr);
	REQUIRE(reader != nullptr);

	const auto key = dsl::StateKey::of("player_guard");
	REQUIRE(key.valid());
	REQUIRE(executor.card_set().states().declaration_of(key)->scope == dsl::StateScope::PLAYER);

	execution::Context context{domain::Player::FIRST, source};

	CHECK(query.player_state(domain::Player::FIRST, key) == 0);
	CHECK_FALSE(query.has_player_state(domain::Player::FIRST, key));
	CHECK_FALSE(executor.can_activate(*reader, context).feasible());

	REQUIRE(executor.execute(*setter, context));
	CHECK(query.player_state(domain::Player::FIRST, key) == 1);
	CHECK(query.has_player_state(domain::Player::FIRST, key));
	CHECK(executor.can_activate(*reader, context).feasible());

	// 玩家级状态挂在玩家身上,不挂在卡上
	CHECK_FALSE(query.has_state(source, key));

	// 指纹覆盖玩家级状态
	const auto before = world.hash();
	modify.set_player_state(domain::Player::FIRST, key, dsl::StateLifetime::UNTIL_END_OF_TURN, 2);
	CHECK(world.hash() != before);

	// 回合结束:UNTIL_END_OF_TURN 清除
	modify.clear_turn_flags();
	CHECK_FALSE(query.has_player_state(domain::Player::FIRST, key));

	// 手动清除
	modify.set_player_state(domain::Player::SECOND, key, dsl::StateLifetime::MANUAL, 3);
	CHECK(query.player_state(domain::Player::SECOND, key) == 3);
	modify.clear_player_state(domain::Player::SECOND, key);
	CHECK_FALSE(query.has_player_state(domain::Player::SECOND, key));
}

TEST_CASE("execution::EffectExecutor 持续修饰:到期/离场后失效")
{
	constexpr domain::CardCode source_code{70300062};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 1);

	const auto* effect = std::get_if<dsl::ActivatedEffect>(&script->effects.front().body);
	REQUIRE(effect != nullptr);

	const auto& resolver = executor.state_resolver();
	CHECK(resolver.attack(source) == 1000);

	// 授予:攻击力 +1000,直到回合结束
	execution::Context context{domain::Player::FIRST, source};
	REQUIRE(executor.execute(*effect, context));
	CHECK(query.lingering_modifiers().size() == 1);
	CHECK(resolver.attack(source) == 2000);

	// 回合结束:持续修饰失效
	const auto hash_with_modifier = world.hash();
	modify.clear_turn_flags();
	CHECK(query.lingering_modifiers().empty());
	CHECK(resolver.attack(source) == 1000);
	CHECK(world.hash() != hash_with_modifier);

	// 再授予一次,离场:失效
	REQUIRE(executor.execute(*effect, context));
	CHECK(resolver.attack(source) == 2000);
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	CHECK(query.lingering_modifiers().empty());
}
