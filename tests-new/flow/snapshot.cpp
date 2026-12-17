#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 快照与恢复")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto summoned = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

	const auto state_hash_before = duel.state().hash();

	const auto snapshot = duel.snapshot();
	const auto random_sequence_before = snapshot.random_sequence;
	const auto before = duel.projection(domain::Player::FIRST);

	// 恢复会重建实例:跨恢复必须用handle,不能持有旧引用
	const auto summoned_handle = duel.handles().handle_of(summoned);
	REQUIRE(summoned_handle.has_value());

	// 继续推进到下一回合,再恢复
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	REQUIRE(duel.restore(snapshot).has_value());

	// 全量状态指纹:比公共投影更强,任何字段没进快照都会在这里露出来
	CHECK(duel.state().hash() == state_hash_before);

	// 随机源也要原样回来
	CHECK(duel.snapshot().random_sequence == random_sequence_before);

	const auto after = duel.projection(domain::Player::FIRST);
	CHECK(after.hash == before.hash);
	CHECK(after.turn_player == before.turn_player);
	CHECK(after.phase == before.phase);

	// 状态也回来了
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);
	CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 旧引用已失效,handle仍然有效且指向同一张(重建后的)实例
	const auto restored = duel.handles().resolve(*summoned_handle);
	REQUIRE(restored.has_value());
	CHECK(state::zone_of(restored->get()) == domain::Zone::MONSTER);
	CHECK(restored->get().code() == plain_monster);
}

TEST_CASE("flow::Duel 公共投影不包含手牌和里侧卡身份")
{
	Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	auto setup = duel.snapshot();
	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(opponent_hand.size() >= 2);
	const auto private_hand = duel.handles().handle_of(opponent_hand[0]).value();
	const auto set_card = duel.handles().handle_of(opponent_hand[1]).value();
	setup.state.cards.at(set_card).placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(setup).has_value());

	const auto first_view = duel.projection(domain::Player::FIRST);
	const auto second_view = duel.projection(domain::Player::SECOND);
	CHECK(first_view.hash == second_view.hash);

	auto altered = duel.snapshot();
	altered.state.cards.at(private_hand).code = weak_defense_monster;
	altered.state.cards.at(set_card).code = weak_defense_monster;
	REQUIRE(duel.restore(altered).has_value());
	CHECK(duel.projection(domain::Player::FIRST).hash == first_view.hash);
	CHECK(duel.projection(domain::Player::SECOND).hash == second_view.hash);
}

TEST_CASE("flow::Duel 快照恢复后仍保留盖放当回合的限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_trap, plain_trap, plain_trap};
	config.decks[1] = {plain_monster, plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_trap, .index = 0};
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};

	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	REQUIRE(duel.can_activate(trap, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);

	const auto trap_handle = duel.handles().handle_of(trap);
	REQUIRE(trap_handle.has_value());

	const auto snapshot = duel.snapshot();

	// 换一回合再恢复:盖放回合必须随快照回来
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	REQUIRE(duel.restore(snapshot).has_value());

	const auto restored = duel.handles().resolve(*trap_handle);
	REQUIRE(restored.has_value());

	// 恢复后仍是"本回合盖放",所以依旧不能发动
	CHECK(duel.can_activate(*restored, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
}

TEST_CASE("flow::Duel 仅改变快照的胜负结果也会改变指纹")
{
	const Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	auto snapshot = duel.snapshot();
	const auto ongoing = duel.hash();
	snapshot.outcome = flow::Outcome{.winner = std::nullopt, .reason = domain::WinReason::LIFE_POINTS};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto draw = duel.hash();
	CHECK(draw != ongoing);
	snapshot.outcome->winner = domain::Player::FIRST;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto first = duel.hash();
	CHECK(first != draw);
	CHECK(first != ongoing);
	snapshot.outcome->winner = domain::Player::SECOND;
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() != draw);
	CHECK(duel.hash() != first);
	CHECK(duel.hash() != ongoing);
}

TEST_CASE("flow::Duel 快照恢复清除已产生的胜负")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	// 一次直接攻击就能打死,便于制造胜负
	config.life_points = 500;
	config.seed = 5;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	// 先手回合不能攻击:过两回合回到自己
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	const auto snapshot = duel.snapshot();
	REQUIRE_FALSE(duel.outcome().has_value());

	REQUIRE(duel.declare_direct_attack(attacker).has_value());
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == domain::Player::FIRST);
	CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
	CHECK(life_of(duel, domain::Player::SECOND) <= 0);

	// 恢复到"攻击之前":胜负必须一起退回去,否则对局被救活
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(life_of(duel, domain::Player::SECOND) == 500);
}

TEST_CASE("flow::DSL 快照恢复后按原状态继续发动并在回合结束时清理")
{
	constexpr domain::CardCode code{70300060};
	constexpr dsl::EffectRef setter{.code = code, .index = 0};
	constexpr dsl::EffectRef reader{.code = code, .index = 1};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(4, code);
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, config.first).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	CHECK_FALSE(duel.can_activate(source, reader).has_value());
	REQUIRE(duel.activate(source, setter).has_value());
	const auto snapshot = duel.snapshot();
	REQUIRE(duel.activate(source, reader).has_value());
	const auto after = duel.hash();
	REQUIRE(duel.restore(snapshot).has_value());
	const auto restored = field_of(duel, config.first).front();
	REQUIRE(duel.activate(restored, reader).has_value());
	CHECK(duel.hash() == after);
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	const state::Query query{duel.state()};
	CHECK_FALSE(query.has_state(restored, dsl::StateKey::of("guard_active")));
	CHECK(query.state_card(restored, dsl::StateKey::of("marked_card"), restored));
}

TEST_CASE("flow::Duel 快照往返保持全量指纹")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == before);

	// 指纹覆盖阶段:推进后必须变化
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.hash() != before);
}

TEST_CASE("flow::Duel 战斗后的快照保留战斗步骤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	// 第一回合没有战斗阶段:过掉双方各一个回合
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 打完一次攻击:战斗步骤停在 END,快照必须把它带回来
	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == before);
	CHECK(duel.turn().phase() == domain::Phase::BATTLE);
}

TEST_CASE("flow::Duel 快照自相矛盾时拒绝恢复")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	auto snapshot = duel.snapshot();

	// 把两张手牌塞进同一个怪兽区槽位
	constexpr domain::Placement slot{domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK}};

	auto placed = 0;
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (!std::holds_alternative<domain::HandPlacement>(card.placement))
		{
			continue;
		}

		card.placement = slot;

		if (++placed == 2)
		{
			break;
		}
	}

	REQUIRE(placed == 2);
	CHECK_FALSE(duel.restore(snapshot).has_value());
}

TEST_CASE("flow::Duel 快照保留持续修饰")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, lingering_attack_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto card = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(card, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef effect{.code = lingering_attack_monster, .index = 0};
	REQUIRE(duel.activate(card, effect).has_value());
	REQUIRE(query.lingering_modifiers().size() == 1);

	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());

	// 持续修饰必须随快照回来(指纹覆盖它)
	CHECK(duel.hash() == before);
	CHECK(query.lingering_modifiers().size() == 1);
}
