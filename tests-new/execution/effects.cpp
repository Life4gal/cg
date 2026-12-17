#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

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
