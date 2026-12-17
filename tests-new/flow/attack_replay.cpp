#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel D5 攻击宣言后变更表示形式,先确认攻击是否继续")
{
	constexpr domain::CardCode moon{14087893};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode defense{70500067};
	constexpr domain::CardCode attack{70500068};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{moon, dragon, stone, defense, attack, damage_step_monster});
	REQUIRE(cards.has_value());

	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	bool direct = false;
	bool book_defender = false;
	bool turn_back = false;
	bool same_link = false;
	SUBCASE("月之书盖放攻击怪兽") {}
	SUBCASE("直接攻击时月之书盖放攻击怪兽")
	{
		direct = true;
	}
	SUBCASE("月之书盖放攻击对象,不卷回且照常翻面战破")
	{
		book_defender = true;
	}
	SUBCASE("连锁2将攻击怪兽变为守备,连锁1恢复攻击表示也不能继续攻击")
	{
		turn_back = true;
	}
	SUBCASE("同一环内转为守备再转回攻击表示")
	{
		turn_back = true;
		same_link = true;
	}

	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, first);
	const auto other = hand_of(duel, second);
	const auto attacker = *duel.handles().handle_of(other.front());
	const auto defender = *duel.handles().handle_of(own.front());
	const auto spell = *duel.handles().handle_of(own[1]);
	constexpr domain::MonsterPlacement monster{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(attacker).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	if (!direct)
	{
		auto& target = snapshot.state.cards.at(defender);
		target.code = stone;
		target.placement = monster;
	}
	// 攻方场上的测试怪兽在伤害计算时抽一张,用于区分攻击中止和没有战斗伤害
	auto& watcher = snapshot.state.cards.at(*duel.handles().handle_of(other[1]));
	watcher.code = damage_step_monster;
	watcher.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_DEFENSE};
	constexpr domain::SpellTrapPlacement set{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	auto& response = snapshot.state.cards.at(spell);
	response.code = turn_back ? attack : moon;
	response.placement = set;
	if (turn_back && !same_link)
	{
		auto& chained = snapshot.state.cards.at(*duel.handles().handle_of(other[2]));
		chained.code = defense;
		chained.placement = set;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto source = *duel.handles().resolve(attacker);
	const auto target = *duel.handles().resolve(defender);
	const auto before = hand_of(duel, second).size();
	selector.chain_accepts = turn_back && !same_link ? 2 : 1;
	if (!book_defender && !turn_back)
	{
		selector.select_last_on_call = 1;
	}
	if (direct)
	{
		REQUIRE(duel.declare_direct_attack(source).has_value());
	}
	else
	{
		REQUIRE(duel.declare_attack(source, target).has_value());
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(state::zone_of(*duel.handles().resolve(spell)) == domain::Zone::GRAVEYARD);
	CHECK(source.get().has_attacked());
	CHECK(life_of(duel, first) == config.life_points);
	CHECK(life_of(duel, second) == config.life_points);
	CHECK(hand_of(duel, second).size() == before + (book_defender ? 1 : 0));
	CHECK(selector.calls == (turn_back ? 0 : 1));
	CHECK(selector.replay_calls == 0);
	if (book_defender)
	{
		CHECK(state::is_face_up_attack(source));
		CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
		CHECK(domain::is_face_up_defense(target.get().move_provenance().placement));
		return;
	}
	if (turn_back)
	{
		CHECK(state::is_face_up_attack(source));
		CHECK(source.get().position_changed());
		CHECK_FALSE(duel.can_declare_attack(source, target).has_value());
	}
	else
	{
		CHECK(state::is_face_down(source));
	}
	if (!direct)
	{
		CHECK(state::is_face_up_attack(target));
	}
}

TEST_CASE("flow::Duel D6 攻击卷回:宣言后对象消失,攻方选择直击或放弃")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {own_destroy_trap, own_destroy_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 93;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 1 只怪兽,结束回合
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(first_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤 1 只怪兽 + 盖 1 张"破坏自己怪兽"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);

	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == own_destroy_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	const auto defender = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(defender != second_hand.end());

	REQUIRE(duel.normal_summon(*defender, main_phase_column(), false).has_value());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手:攻击后手的怪兽;宣言窗口里后手用自己的陷阱破坏那只怪兽 → 卷回
	advance_to(duel, domain::Phase::BATTLE);

	const auto life_before = life_of(duel, domain::Player::SECOND);
	SUBCASE("继续直击")
	{
		selector.replay_index = 1;
	}
	SUBCASE("放弃攻击")
	{
		selector.replay_index = 0;
	}
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_attack(first_monster, *defender).has_value());
	CHECK(selector.chain_accepts == 0);

	CHECK(state::zone_of(defender->get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - (selector.replay_index == 1 ? 1000 : 0));
	CHECK(selector.replay_calls == 1);
	CHECK(selector.replay_player == domain::Player::FIRST);
	CHECK(selector.replay_attacker == first_monster);
	REQUIRE(selector.replay_choices.size() == 2);
	CHECK(std::holds_alternative<execution::CancelAttack>(selector.replay_choices[0]));
	CHECK(std::holds_alternative<execution::DirectAttack>(selector.replay_choices[1]));
	CHECK(first_monster.get().has_attacked());
	const auto again = duel.can_declare_direct_attack(first_monster);
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error().reason == domain::RejectReason::ALREADY_PERFORMED);
	advance_to(duel, domain::Phase::MAIN_2);
	const auto change = duel.can_change_position(first_monster, domain::Position::FACE_UP_DEFENSE);
	REQUIRE_FALSE(change.has_value());
	CHECK(change.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel D6 卷回只重新选择攻击对象,保留宣言与连锁结果")
{
	constexpr domain::CardCode return_trap{70500069};
	constexpr domain::CardCode watcher{70500070};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, weak_defense_monster, direct_attacker, zero_monster, return_trap, watcher});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	auto snapshot = duel.snapshot();
	const auto defenders = hand_of(duel, first);
	const auto attackers = hand_of(duel, second);
	const auto attacker = *duel.handles().handle_of(attackers[0]);
	const auto removed = *duel.handles().handle_of(defenders[0]);
	const auto remaining = *duel.handles().handle_of(defenders[1]);
	const auto extra = *duel.handles().handle_of(defenders[2]);
	const auto trap = *duel.handles().handle_of(defenders[3]);
	constexpr domain::MonsterPlacement front{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	auto& source = snapshot.state.cards.at(attacker);
	source.placement = front;
	// 攻击宣言时抽一,伤害步骤开始时恢复 100 LP,零伤害时也能分别计数
	auto& observer = snapshot.state.cards.at(*duel.handles().handle_of(attackers[1]));
	observer.code = watcher;
	observer.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_DEFENSE};
	auto& response = snapshot.state.cards.at(trap);
	response.code = return_trap;
	response.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	// 守方陷阱固定选择第一格回手。其余怪兽同名,按实例核对候选与战破对象。
	snapshot.state.cards.at(removed).placement = front;

	std::optional<flow::Handle> declared{removed};
	std::optional<flow::Handle> destroyed{};
	bool empty = false;
	bool direct = false;
	bool invalid = false;
	SUBCASE("只剩一只,重选该怪兽")
	{
		selector.replay_index = 1;
		destroyed = remaining;
	}
	SUBCASE("只剩一只,放弃攻击")
	{
		selector.replay_index = 0;
	}
	SUBCASE("离场的是其他怪兽,可以再次选择原对象")
	{
		declared = remaining;
		selector.replay_index = 1;
		destroyed = remaining;
	}
	SUBCASE("两只同名怪兽中选择第二只")
	{
		auto& another = snapshot.state.cards.at(extra);
		another.code = weak_defense_monster;
		another.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK};
		selector.replay_index = 2;
		destroyed = extra;
	}
	SUBCASE("有怪兽且效果允许直击")
	{
		source.code = direct_attacker;
		SUBCASE("放弃")
		{
			selector.replay_index = 0;
		}
		SUBCASE("直击")
		{
			selector.replay_index = 1;
			direct = true;
		}
		SUBCASE("攻击怪兽")
		{
			selector.replay_index = 2;
			destroyed = remaining;
		}
		SUBCASE("原本宣言直击,卷回后改选怪兽")
		{
			declared.reset();
			selector.replay_index = 2;
			destroyed = remaining;
		}
	}
	SUBCASE("攻击力为零,空场时仍要询问")
	{
		source.code = zero_monster;
		empty = true;
		SUBCASE("直击进入伤害步骤")
		{
			selector.replay_index = 1;
			direct = true;
		}
		SUBCASE("放弃跳过伤害步骤")
		{
			selector.replay_index = 0;
		}
	}
	SUBCASE("候选下标越界")
	{
		selector.replay_index = 2;
		invalid = true;
	}

	if (!empty)
	{
		auto& target = snapshot.state.cards.at(remaining);
		target.code = weak_defense_monster;
		target.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(attacker);
	const auto before = hand_of(duel, second).size();
	selector.chain_accepts = 1;
	const auto result = declared.has_value() ? duel.declare_attack(monster, *duel.handles().resolve(*declared)) : duel.declare_direct_attack(monster);
	if (invalid)
	{
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	}
	else
	{
		REQUIRE(result.has_value());
	}
	CHECK(selector.calls == 1);
	CHECK(selector.replay_calls == 1);
	CHECK(selector.replay_player == second);
	CHECK(selector.replay_attacker == monster);
	CHECK(state::zone_of(*duel.handles().resolve(removed)) == domain::Zone::HAND);
	CHECK(state::zone_of(*duel.handles().resolve(trap)) == domain::Zone::GRAVEYARD);
	CHECK(monster.get().has_attacked());
	CHECK(hand_of(duel, second).size() == before + 1);
	CHECK(life_of(duel, second) == config.life_points + (direct || destroyed.has_value() ? 100 : 0));
	const auto damage = (direct && !empty ? 1000 : 0) + (destroyed.has_value() ? 500 : 0);
	CHECK(life_of(duel, first) == config.life_points - damage);

	const auto& choices = selector.replay_choices;
	REQUIRE_FALSE(choices.empty());
	CHECK(std::holds_alternative<execution::CancelAttack>(choices.front()));
	std::size_t index = 1;
	if (empty || source.code == direct_attacker)
	{
		REQUIRE(index < choices.size());
		CHECK(std::holds_alternative<execution::DirectAttack>(choices[index]));
		index += 1;
	}
	for (const auto handle: {remaining, extra})
	{
		const auto card = *duel.handles().resolve(handle);
		if (!domain::is_monster_zone(snapshot.state.cards.at(handle).placement))
		{
			CHECK(state::zone_of(card) == domain::Zone::HAND);
			continue;
		}
		REQUIRE(index < choices.size());
		REQUIRE(std::holds_alternative<execution::AttackMonster>(choices[index]));
		CHECK(std::get<execution::AttackMonster>(choices[index]).target == card);
		CHECK(state::zone_of(card) == (destroyed == handle ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
		index += 1;
	}
	CHECK(index == choices.size());
	advance_to(duel, domain::Phase::MAIN_2);
	const auto change = duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE);
	REQUIRE_FALSE(change.has_value());
	CHECK(change.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 攻击:效果允许直击,但不能直接攻击自己的怪兽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {direct_attacker, direct_attacker, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = make_deck(10, plain_monster);
	config.hand_size = 5;
	config.seed = 101;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤"可以直接攻击"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto direct = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == direct_attacker;
		}
	);
	REQUIRE(direct != first_hand.end());
	REQUIRE(duel.normal_summon(*direct, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:召唤 1 只怪兽(先手场上就会有对方怪兽)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(second_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::BATTLE);

	// 对方场上有怪兽,但"可以直接攻击"的效果让它仍然能直击
	CHECK(duel.can_declare_direct_attack(*direct).has_value());

	// 自己的怪兽永远不能作为宣言对象(攻击对象变更由效果另行处理)
	CHECK(duel.can_declare_attack(*direct, *direct).error().reason == domain::RejectReason::INVALID_TARGET);

	const auto life_before = life_of(duel, domain::Player::SECOND);
	REQUIRE(duel.declare_direct_attack(*direct).has_value());
	CHECK(selector.replay_calls == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - 1000);
}

TEST_CASE("flow::Duel 攻击对象变更:直接攻击被改成攻击怪兽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {direct_attacker, direct_attacker, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = {redirect_trap, weak_defense_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 113;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤"可以直接攻击"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto attacker = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == direct_attacker;
		}
	);
	REQUIRE(attacker != first_hand.end());
	REQUIRE(duel.normal_summon(*attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:召唤弱怪兽 + 盖"攻击对象变更"陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto weak = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == weak_defense_monster;
		}
	);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == redirect_trap;
		}
	);
	REQUIRE(weak != second_hand.end());
	REQUIRE(trap != second_hand.end());

	REQUIRE(duel.normal_summon(*weak, main_phase_column(), false).has_value());
	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手宣言直接攻击(有直击效果,对方场上有怪兽也可以);
	// 宣言窗口里后手用陷阱把攻击对象改成自己那只弱怪兽
	advance_to(duel, domain::Phase::BATTLE);
	const auto life_before = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(*attacker).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(selector.replay_calls == 0);

	// 攻击打到弱怪兽身上:它被战斗破坏,且没有直击伤害
	CHECK(state::zone_of(weak->get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	// 战斗伤害按怪兽之间的攻守差(1000 - 500),不是直击的 1000
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - 500);
	CHECK(state::zone_of(attacker->get()) == domain::Zone::MONSTER);
}

TEST_CASE("flow::Duel 攻击无效:攻击宣言窗口里无效攻击")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {negate_attack_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 127;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤攻击者
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖攻击无效陷阱,同时召唤一只怪兽(这样直接攻击不成立,必须指定对象)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == negate_attack_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	const auto defender = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(defender != second_hand.end());
	REQUIRE(duel.normal_summon(*defender, main_phase_column(), false).has_value());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手攻击;宣言窗口里后手用陷阱无效这次攻击
	advance_to(duel, domain::Phase::BATTLE);
	const auto life_before = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_attack(attacker, *defender).has_value());
	CHECK(selector.chain_accepts == 0);

	// 攻击被无效:没有伤害,双方怪兽都还在;陷阱送墓
	CHECK(selector.replay_calls == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before);
	CHECK(state::zone_of(attacker.get()) == domain::Zone::MONSTER);
	CHECK(state::zone_of(defender->get()) == domain::Zone::MONSTER);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);

	// 攻击已经宣言过:本回合不能再攻击
	CHECK(duel.can_declare_attack(attacker, *defender).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}
