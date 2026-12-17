#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 同一次效果伤害区分平局、单方胜出与未结束")
{
	constexpr domain::CardCode mutual_damage{70500042};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{mutual_damage, damage_spell});
	REQUIRE(cards.has_value());

	flow::DuelConfig config{};
	config.life_points = 1000;
	auto spell = mutual_damage;
	SUBCASE("双方同时归零") {}
	SUBCASE("仅对方归零")
	{
		spell = damage_spell;
	}
	SUBCASE("双方仍有生命值")
	{
		config.life_points = 2000;
	}

	config.decks[0] = make_deck(10, spell);
	config.decks[1] = make_deck(10, spell);
	const dsl::EffectRef effect{.code = spell, .index = 0};
	for (const auto first: {domain::Player::FIRST, domain::Player::SECOND})
	{
		TestSelector selector{};
		config.first = first;
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto before = duel.snapshot();
		const auto before_hash = duel.hash();
		REQUIRE(duel.activate(hand_of(duel, first).front(), effect).has_value());
		CHECK(life_of(duel, domain::opponent_of(first)) == config.life_points - 1000);
		CHECK(life_of(duel, first) == (spell == mutual_damage ? config.life_points - 1000 : config.life_points));

		const auto after = duel.snapshot();
		const auto after_hash = duel.hash();
		REQUIRE(duel.restore(before).has_value());
		CHECK_FALSE(duel.outcome().has_value());
		CHECK(duel.hash() == before_hash);
		CHECK(duel.can_advance_phase().has_value());
		REQUIRE(duel.restore(after).has_value());
		CHECK(duel.hash() == after_hash);
		if (config.life_points == 2000)
		{
			CHECK_FALSE(duel.outcome().has_value());
			CHECK(duel.advance_phase().has_value());
			continue;
		}

		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		if (spell == mutual_damage)
		{
			CHECK(duel.outcome()->is_draw());
			CHECK_FALSE(duel.outcome()->winner.has_value());
		}
		else
		{
			CHECK_FALSE(duel.outcome()->is_draw());
			CHECK(duel.outcome()->winner == first);
		}
		CHECK(duel.catalog().empty());
		CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());
		const auto advance = duel.advance_phase();
		REQUIRE_FALSE(advance.has_value());
		CHECK(advance.error().reason == domain::RejectReason::DUEL_FINISHED);
		const auto activate = duel.activate(hand_of(duel, first).front(), effect);
		REQUIRE_FALSE(activate.has_value());
		CHECK(activate.error().reason == domain::RejectReason::DUEL_FINISHED);
		CHECK(duel.hash() == after_hash);
	}
}

TEST_CASE("flow::Duel 响应伤害已决胜时停止后续处理")
{
	constexpr domain::CardCode damage_trap{70500043};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage_trap, damage_spell, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, damage_trap);
	SUBCASE("连锁二先决胜，连锁一不再造成伤害")
	{
		config.decks[1] = make_deck(10, damage_spell);
	}
	SUBCASE("攻击宣言时决胜，不再计算战斗伤害")
	{
		config.decks[1] = make_deck(10, plain_monster);
	}
	config.life_points = 1000;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, domain::Player::FIRST).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	if (config.decks[1].front() == damage_spell)
	{
		selector.chain_accepts = 1;
		constexpr dsl::EffectRef effect{.code = damage_spell, .index = 0};
		REQUIRE(duel.activate(source, effect).has_value());
	}
	else
	{
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
		advance_to(duel, domain::Phase::BATTLE);
		selector.chain_accepts = 1;
		REQUIRE(duel.declare_direct_attack(source).has_value());
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == 0);
	CHECK(life_of(duel, domain::Player::FIRST) == 1000);
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == domain::Player::FIRST);
	CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel 强欲之壶发动时必须能抽两张")
{
	constexpr domain::CardCode draw_two{55144522};
	constexpr dsl::EffectRef effect{.code = draw_two, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{draw_two});
	REQUIRE(cards.has_value());

	// 先手第一回合没有通常抽卡,起手后的余量就是发动时的余量
	// - 目录、可行性判定和实际发动必须一致,不足时魔法仍在手牌
	for (const auto remaining: {0uz, 1uz, 2uz})
	{
		CAPTURE(remaining);
		TestSelector selector{};
		flow::DuelConfig config{};
		config.decks[0] = make_deck(config.hand_size + remaining, draw_two);
		config.decks[1] = make_deck(10, draw_two);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		const auto before = duel.hash();
		const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
		REQUIRE(entries.size() == config.hand_size);
		for (const auto& entry: entries)
		{
			CHECK(entry.available == (remaining == 2));
		}
		CHECK(duel.can_activate(source, effect).has_value() == (remaining == 2));
		CHECK(duel.hash() == before);
		const auto activated = duel.activate(source, effect);
		if (remaining < 2)
		{
			REQUIRE_FALSE(activated.has_value());
			CHECK(activated.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
			CHECK(duel.hash() == before);
			CHECK(state::zone_of(source) == domain::Zone::HAND);
		}
		else
		{
			REQUIRE(activated.has_value());
			CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
			CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
		}
		CHECK_FALSE(duel.outcome().has_value());
	}
}

TEST_CASE("flow::Duel 合法发动后连锁响应使抽卡不足")
{
	constexpr domain::CardCode draw_two{55144522};
	constexpr domain::CardCode force_draw{70500044};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{draw_two, force_draw, damage_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, force_draw);
	// 后手起手五张、通常抽一张,发动时还剩2/3/4张,连锁二再令其抽二
	SUBCASE("连锁一处理时已无牌")
	{
		config.decks[1] = make_deck(8, draw_two);
	}
	SUBCASE("连锁一处理时只剩一张")
	{
		config.decks[1] = make_deck(9, draw_two);
	}
	SUBCASE("连锁一恰好抽完")
	{
		config.decks[1] = make_deck(10, draw_two);
	}
	SUBCASE("连锁二抽卡不足，连锁一不再造成伤害")
	{
		// 两张陷阱发动时都还剩三张,连锁三先抽二,连锁二只能抽到一张
		config.decks[1] = make_deck(9, damage_spell);
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = config.decks[1].front();
	const auto responses = spell == damage_spell ? 2uz : 1uz;
	for (const auto column: std::array{domain::FieldColumn::C1, domain::FieldColumn::C2} | std::views::take(responses))
	{
		const domain::Placement placement{domain::SpellTrapPlacement{.column = column, .position = domain::Position::FACE_DOWN_DEFENSE}};
		REQUIRE(duel.set_spell_trap(hand_of(duel, domain::Player::FIRST).front(), placement).has_value());
	}
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	const dsl::EffectRef effect{.code = spell, .index = 0};
	const state::Query query{duel.state()};
	const auto remaining = query.deck_peek(domain::Player::SECOND, 4);
	REQUIRE(remaining.cards.size() >= 2);
	REQUIRE(duel.can_activate(source, effect).has_value());
	selector.chain_accepts = responses;
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(duel.chain().empty());
	CHECK(life_of(duel, domain::Player::FIRST) == config.life_points);
	for (const auto card: remaining.cards)
	{
		CHECK(state::zone_of(card) == domain::Zone::HAND);
	}
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 0);
	if (config.decks[1].size() == 10)
	{
		CHECK_FALSE(duel.outcome().has_value());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	}
	else
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->winner == domain::Player::FIRST);
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
		// 原版内核发出胜负消息时尚未执行连锁结束送墓,终局快照应保留场上的魔陷
		CHECK(state::zone_of(source) == domain::Zone::SPELL_TRAP);
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == responses);
		const auto snapshot = duel.snapshot();
		const auto hash = duel.hash();
		REQUIRE(duel.restore(snapshot).has_value());
		CHECK(duel.hash() == hash);
		CHECK(duel.catalog().empty());
	}
}

TEST_CASE("flow::Duel 抽卡不足时保留本环按实抽数进行的选择,停止追加召唤")
{
	// 夹具模拟星云新宇侠按实抽数选卡,另加一次召唤请求以区分两次选择的时点
	// - 实抽非零时在效果体内选卡,只有抽足三张才轮到流程层询问是否追加召唤
	constexpr domain::CardCode monster{70500046};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, plain_monster});
	REQUIRE(cards.has_value());
	for (const auto remaining: {0uz, 1uz, 2uz, 3uz})
	{
		CAPTURE(remaining);
		TestSelector selector{};
		flow::DuelConfig config{};
		config.decks[0] = make_deck(5 + remaining, monster);
		config.decks[1] = make_deck(10, plain_monster);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
		REQUIRE(duel.activate(source, {.code = monster, .index = 0}).has_value());
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
		if (remaining == 3)
		{
			CHECK_FALSE(duel.outcome().has_value());
			CHECK(selector.calls == 2);
			CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 2);
			CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
			continue;
		}
		CHECK(hand_of(duel, domain::Player::FIRST).size() == 4 + remaining);
		CHECK(selector.calls == (remaining == 0 ? 0 : 1));
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->winner == domain::Player::SECOND);
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
	}
}

TEST_CASE("flow::Duel 效果伤害令生命值归零后不再执行之后的抽卡")
{
	// 问答16121的实卡为失去LP,此处用效果伤害只验证归零后不再抽卡的先后关系
	// - 用剩余1 LP的对照组确认抽卡确实可执行
	constexpr domain::CardCode spell{70500047};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell});
	REQUIRE(cards.has_value());
	for (const auto life: {1000, 1001})
	{
		TestSelector selector{};
		flow::DuelConfig config{};
		config.life_points = life;
		config.decks[0] = make_deck(10, spell);
		config.decks[1] = make_deck(10, spell);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.activate(source, {.code = spell, .index = 0}).has_value());
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == (life == 1000 ? 5 : 0));
		CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == (life == 1000 ? 5 : 0));
		if (life == 1000)
		{
			REQUIRE(duel.outcome().has_value());
			CHECK(duel.outcome()->winner == domain::Player::SECOND);
			CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		}
		else
		{
			CHECK_FALSE(duel.outcome().has_value());
		}
	}
}

TEST_CASE("flow::Duel 抽卡张数求值失败时报告结算错误")
{
	// 主动发动时没有关联事件,event_amount无法求值。即便卡组为空也不能据此判负
	constexpr domain::CardCode spell{70500049};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(5, spell);
	config.decks[1] = make_deck(10, spell);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::FIRST).front();
	const auto result = duel.activate(source, {.code = spell, .index = 0});
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().reason == domain::RejectReason::RESOLUTION_FAILED);
	CHECK(result.error().detail.contains("70500049"));
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(duel.chain().empty());
}
