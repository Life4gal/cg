#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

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
