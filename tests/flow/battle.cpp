#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 直接攻击造成伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 9;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 → 结束回合
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker_card = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker_card, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:直接结束回合(不召唤)
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手进入战斗阶段:直接攻击
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.can_declare_direct_attack(attacker_card).has_value());
	REQUIRE(duel.declare_direct_attack(attacker_card).has_value());

	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 同一怪兽本回合不能再次攻击
	CHECK(duel.can_declare_direct_attack(attacker_card).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 怪兽互攻同归于尽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 13;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手召唤
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手召唤
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手战斗阶段:攻击后手怪兽(双方1000/1000 → 互相破坏,无伤害)
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(defender.get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 问号攻击力在怪兽区按零起算，战斗使用修饰后的当前攻击力")
{
	const TempDirectory directory{"cg-battle-unknown"};
	constexpr domain::CardCode code{70200044};
	std::string effects;
	int damage = 1000;
	SUBCASE("无设置时按零攻战破") {}
	SUBCASE("原本攻击力设为 1800 后下降 800，与 1000 攻同归于尽")
	{
		effects = R"(,"effects":[{"type":"static","apply_to":{"eq":[{"call":"this_card"},{"call":"$"}]},"modifiers":[
			{"call":"add_numeric_property","args":{"property":"ATTACK","value":-800}},
			{"call":"set_base_numeric_property","args":{"property":"ATTACK","value":1800}}
		]}])";
		damage = 0;
	}
	write_script(directory.path(), "70200044.json", R"({"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":4,"attack":"?","defense":0}})" + effects + "}");
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code, plain_monster});
	REQUIRE(cards);
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = {code};
	config.decks[1] = make_deck(2, plain_monster);
	config.hand_size = 1;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(defender, main_phase_column(), false));
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false));
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender));
	CHECK(state::zone_of(defender) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(attacker) == (damage ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
	CHECK(life_of(duel, domain::Player::FIRST) == 8000 - damage);
}

TEST_CASE("flow::Duel B1 战破抗性在伤害计算时同时判定,不抵消伤害")
{
	constexpr domain::CardCode protector{70500056};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{protector, plain_monster, weak_defense_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	auto code = plain_monster;
	bool protected_defender = false;
	SUBCASE("同攻时提供抗性的守方被战破,攻方留场") {}
	SUBCASE("低攻撞高攻时只受伤,没有战破事件")
	{
		code = weak_defense_monster;
	}
	SUBCASE("高攻攻击低攻时守方受伤但不战破")
	{
		code = weak_defense_monster;
		protected_defender = true;
	}
	config.decks[0] = {protected_defender ? code : protector};
	config.decks[1] = make_deck(2, protected_defender ? protector : code);
	config.hand_size = 1;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(defender, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());
	CHECK(state::is_monster_zone(attacker));
	CHECK(life_of(duel, domain::Player::FIRST) == (protected_defender ? 7500 : 8000));
	if (code == plain_monster)
	{
		CHECK(life_of(duel, domain::Player::SECOND) == 8000);
		CHECK(state::zone_of(defender) == domain::Zone::GRAVEYARD);
		const auto& reason = defender.get().move_provenance().reason;
		CHECK(reason.contains(domain::Reason::BATTLE));
		CHECK(reason.contains(domain::Reason::BATTLE_DESTROY));
		CHECK_FALSE(reason.contains(domain::Reason::DESTROY));
	}
	else
	{
		CHECK(life_of(duel, domain::Player::SECOND) == (protected_defender ? 8000 : 7500));
		CHECK(state::is_monster_zone(defender));
	}
}

TEST_CASE("flow::Duel D3 巨大老鼠在伤害步骤结束时由原持有者选发")
{
	constexpr domain::CardCode rat{97017120};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode watcher{70500063};
	constexpr domain::CardCode restricted{70500064};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{rat, dragon, stone, watcher, restricted, tribute_monster});
	REQUIRE(cards.has_value());

	class RatSelector final : public TestSelector
	{
	public:
		bool decline{};
		std::vector<domain::Player> offered{};
		std::vector<domain::Player> selected{};
		std::vector<domain::Player> summoned{};
		std::size_t end_triggers{};

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			CHECK(decision.candidates.size() == 1);
			for (const auto& choice: decision.candidates)
			{
				const auto card = choice.source.card;
				if (decision.optional)
				{
					CHECK(card.get().code() == domain::CardCode{97017120});
					CHECK(choice.window.source == dsl::TriggerSource{domain::EventCode::BATTLE_DESTROYED});
					CHECK(choice.window.payload.sole_card() == &card.get());
					CHECK(state::zone_of(card) == domain::Zone::GRAVEYARD);
					CHECK(card.get().owner() == decision.player);
					offered.push_back(decision.player);
				}
				else if (choice.window.source == dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS})
				{
					CHECK(choice.window.payload.sole_card() == &card.get());
					CHECK(domain::is_face_up_attack(card.get().placement()));
					summoned.push_back(decision.player);
				}
				else
				{
					CHECK(choice.window.source == dsl::TriggerSource{dsl::PeriodRef{domain::DamageStep::END}});
					CHECK(offered.empty());
					end_triggers += 1;
				}
			}
			if (decision.optional && decline)
			{
				return {};
			}
			return TestSelector::choose_triggers(decision);
		}

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			CHECK(decision.min == 1);
			CHECK(decision.max == 1);
			CHECK(decision.candidates.size() == 2);
			selected.push_back(decision.player);
			execution::Group result{};
			for (const auto card: decision.candidates)
			{
				CHECK(state::zone_of(card) == domain::Zone::DECK);
				CHECK(card.get().owner() == decision.player);
				if (card.get().code() == domain::CardCode{70500063})
				{
					result.push_back(card);
				}
				else
				{
					CHECK(card.get().code() == domain::CardCode{97017120});
				}
			}
			return result;
		}
	};

	RatSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 5;
	config.decks[0] = make_deck(11, dragon);
	config.decks[1] = make_deck(11, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);
	auto snapshot = duel.snapshot();
	const auto place = [&](const domain::Player player, const std::size_t index, const domain::CardCode code) -> flow::Handle
	{
		const auto handle = *duel.handles().handle_of(hand_of(duel, player)[index]);
		auto& card = snapshot.state.cards.at(handle);
		card.code = code;
		card.placement = domain::MonsterPlacement{.column = domain::field_columns[index], .position = domain::Position::FACE_UP_ATTACK};
		return handle;
	};
	// 在第二回合战斗阶段预置双方场面,以下所有场景都从实际攻击宣言开始
	const auto attacker = place(second, 0, dragon);
	const auto defender = place(first, 0, rat);
	for (const auto& board: snapshot.state.player_boards)
	{
		const auto& deck = board.deck_zones;
		REQUIRE(deck.size() >= 5);
		snapshot.state.cards.at(deck[0]).code = watcher;
		snapshot.state.cards.at(deck[1]).code = rat;
		snapshot.state.cards.at(deck[2]).code = restricted;
		snapshot.state.cards.at(deck[3]).code = stone;
		snapshot.state.cards.at(deck[4]).code = tribute_monster;
	}
	std::vector<domain::Player> offers{first};
	std::vector<domain::Player> resolutions{first};
	bool end_trigger = false;
	SUBCASE("卡组里同名卡和攻击力恰为1500的地属性怪兽可选") {}
	SUBCASE("放过后不选卡")
	{
		selector.decline = true;
		resolutions.clear();
	}
	SUBCASE("只有属性、攻击力或苏生限制不符的怪兽时不询问")
	{
		const auto& deck = snapshot.state.player_boards[0].deck_zones;
		snapshot.state.cards.at(deck[0]).code = dragon;
		snapshot.state.cards.at(deck[1]).code = dragon;
		offers.clear();
		resolutions.clear();
	}
	SUBCASE("场上和墓地的其他老鼠均不触发")
	{
		snapshot.state.cards.at(defender).code = tribute_monster;
		place(first, 1, rat);
		const auto previous = *duel.handles().handle_of(hand_of(duel, first)[2]);
		snapshot.state.cards.at(previous).code = rat;
		snapshot.state.cards.at(previous).placement = domain::GraveyardPlacement{};
		offers.clear();
		resolutions.clear();
	}
	SUBCASE("同攻互破按回合玩家优先入链,逆序选卡")
	{
		snapshot.state.cards.at(attacker).code = rat;
		offers = {second, first};
		resolutions = {first, second};
	}
	SUBCASE("控制权改变后回到原持有者墓地")
	{
		snapshot.state.cards.at(defender).owner = second;
		offers = {second};
		resolutions = {second};
		SUBCASE("由原持有者发动") {}
		SUBCASE("原持有者满场时不询问")
		{
			for (std::size_t index = 1; index < domain::field_columns.size(); ++index)
			{
				place(second, index, dragon);
			}
			offers.clear();
			resolutions.clear();
		}
	}
	SUBCASE("伤害步骤结束时的必发和战破选发在同一条链")
	{
		place(second, 1, watcher);
		end_trigger = true;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(duel.declare_attack(*duel.handles().resolve(attacker), *duel.handles().resolve(defender)).has_value());
	CHECK(state::zone_of(*duel.handles().resolve(defender)) == domain::Zone::GRAVEYARD);
	CHECK(selector.offered == offers);
	CHECK(selector.selected == resolutions);
	CHECK(selector.end_triggers == (end_trigger ? 1 : 0));
	CHECK(std::ranges::is_permutation(selector.summoned, resolutions));
	const auto links = resolutions.size() + (end_trigger ? 1 : 0);
	if (links == 0)
	{
		CHECK(selector.chain_lengths.empty());
	}
	else
	{
		REQUIRE_FALSE(selector.chain_lengths.empty());
		CHECK(selector.chain_lengths.front() == links);
	}
}

TEST_CASE("flow::Duel 战斗:守备被战破不产生战斗伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, plain_monster};
	config.decks[1] = {weak_defense_monster, weak_defense_monster};
	config.hand_size = 1;
	config.seed = 11;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 1000 攻;后手:里侧守备盖一只 500/200
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, true).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手进入战斗阶段:攻击那只盖放的守备怪兽
	advance_to(duel, domain::Phase::BATTLE);
	const auto handle = duel.handles().handle_of(attacker);
	REQUIRE(handle.has_value());

	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 守备战破:对手不扣血,里侧守备在伤害计算前翻面
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
}

TEST_CASE("flow::Duel 战斗:攻击力低于守备力时攻击方受差值伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {weak_defense_monster, weak_defense_monster};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 13;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, true).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 500 攻打 1000 守:双方都不破坏,攻击方受差值战斗伤害(1000 - 500)
	CHECK(life_of(duel, domain::Player::FIRST) == 7500);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::MONSTER) == 1);
}

TEST_CASE("flow::Duel 战斗:召唤当回合可以攻击")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto first = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(first, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 第三回合:召唤后立刻进战斗阶段,当回合召唤的怪兽可以攻击
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(second, domain::FieldColumn::C2, false).has_value());

	advance_to(duel, domain::Phase::BATTLE);

	CHECK(duel.can_declare_direct_attack(second).has_value());
	REQUIRE(duel.declare_direct_attack(second).has_value());
	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
}

TEST_CASE("flow::Duel 伤害计算时开启时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, damage_step_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();
	const auto deck_before = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);

	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 伤害计算时触发一次抽卡
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == deck_before - 1);
}

TEST_CASE("flow::Battle 步骤机")
{
	flow::Battle battle{};

	CHECK(battle.battle_step() == domain::BattleStep::START);
	CHECK_FALSE(battle.is_in_damage_step());

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.battle_step() == domain::BattleStep::BATTLE);

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.is_in_damage_step());
	CHECK(battle.damage_step() == domain::DamageStep::START);

	// 伤害步骤 5 段,走完不再前进
	auto damage_steps = 1uz;
	while (battle.advance_damage_step())
	{
		damage_steps += 1;
	}
	CHECK(damage_steps == 5);
	CHECK(battle.damage_step() == domain::DamageStep::END);

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.battle_step() == domain::BattleStep::END);
	CHECK_FALSE(battle.advance_battle_step());

	battle = {};
	CHECK(battle.battle_step() == domain::BattleStep::START);
	CHECK_FALSE(battle.is_in_damage_step());
}

TEST_CASE("flow::Duel 响应窗口:攻击宣言时对方发动盖放的陷阱")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap};
	config.decks[1] = make_deck(10, plain_monster);
	config.hand_size = 5;
	config.seed = 71;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto trap = std::ranges::find_if(first_hand,
	                                       [](const state::reference_slot_type card) noexcept -> bool
	                                       {
		                                       return card.get().code() == plain_trap;
	                                       });
	REQUIRE(trap != first_hand.end());

	// 先手:只盖 1 张陷阱(不召唤,场上留空)
	advance_to(duel, domain::Phase::MAIN_1);

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤怪兽 → 战斗阶段直接攻击
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::BATTLE);

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();
	const auto life_before = life_of(duel, domain::Player::FIRST);

	// 攻击宣言的响应窗口:对方(先手)可以发动盖放的陷阱
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());
	CHECK(selector.chain_accepts == 0);

	// 陷阱结算:先手抽 1 并送墓;攻击照常结算
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::FIRST) == life_before - 1000);
}

TEST_CASE("flow::Duel B3 手牌突进在伤害步骤开始至伤害计算前发动,神之宣告可以连锁")
{
	constexpr domain::CardCode rush{70046172};
	constexpr domain::CardCode moon{14087893};
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{rush, judgment, plain_monster, moon});
	REQUIRE(cards.has_value());
	class HintSelector final : public TestSelector
	{
	public:
		std::vector<bool> hints;

		auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			hints.push_back(decision.has_hint);
			return TestSelector::choose_chain(decision);
		}
	};
	HintSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = {plain_monster, rush, moon};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, config.first).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto monster = std::ranges::find_if(
		hand,
		[](const auto card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(monster != hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::BATTLE);
	// 神之宣告响应召唤之际。自己召唤成功和战斗阶段入口均有可选项,月之书只提示对方召唤
	REQUIRE(selector.hints == std::vector<bool>{true, false, false});
	selector.hints.clear();
	selector.chain_windows.clear();
	// 攻击宣言时月之书和突进都可选,进入伤害步骤后只有突进符合条件
	selector.chain_passes = 1;
	auto damage = 1000;
	auto life = config.life_points;
	SUBCASE("全程放过,伤害计算时不再提供突进") {}
	SUBCASE("伤害计算前发动突进")
	{
		selector.chain_passes = 2;
		selector.chain_accepts = 1;
		damage = 1700;
	}
	SUBCASE("伤害步骤开始时发动突进并被神之宣告无效")
	{
		selector.chain_accepts = 2;
		life /= 2;
	}
	const auto passed = selector.chain_accepts == 0;
	REQUIRE(duel.declare_direct_attack(*monster).has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	CHECK(selector.chain_windows.front().size() == 2);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_windows[1].front().effect.code == rush);
	if (passed)
	{
		CHECK(selector.hints == std::vector<bool>{true, false, true});
		REQUIRE(selector.chain_windows.size() == 3);
		REQUIRE(selector.chain_windows.back().size() == 1);
		CHECK(selector.chain_windows.back().front().effect.code == rush);
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(life_of(duel, config.first) == life - damage);
	CHECK(state::zone_of(trap) == (life == config.life_points ? domain::Zone::SPELL_TRAP : domain::Zone::GRAVEYARD));
}

TEST_CASE("flow::Duel 伤害步骤限制:只允许声明 DAMAGE_STEP 的效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	// 后手卡组只放这两种陷阱:保证开局能盖下两张(不需要召唤怪兽,先手直接攻击即可)
	config.decks[1] = {damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain,
	                   damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop};
	config.hand_size = 5;
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤攻击者
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖两张"伤害步骤开始时"的陷阱(一张声明 DAMAGE_STEP,一张不声明)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto plain_trap_card = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_step_trap_plain;
		}
	);
	const auto prop_trap_card = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_step_trap_prop;
		}
	);
	REQUIRE(plain_trap_card != second_hand.end());
	REQUIRE(prop_trap_card != second_hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	constexpr domain::Placement set_c2{domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*plain_trap_card, set_c1).has_value());
	REQUIRE(duel.set_spell_trap(*prop_trap_card, set_c2).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手直接攻击(后手空场);伤害步骤开始时,:只有声明 DAMAGE_STEP 的那张能发动
	advance_to(duel, domain::Phase::BATTLE);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	CHECK(state::zone_of(prop_trap_card->get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(plain_trap_card->get()) == domain::Zone::SPELL_TRAP);
}

TEST_CASE("flow::Duel 战斗:攻击表示时攻击力低的一方被破坏并受伤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {weak_defense_monster, weak_defense_monster};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手用攻击表示出场
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 500 攻打 1000 攻:攻击方破坏,攻击方受差值伤害
	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(defender.get()) == domain::Zone::MONSTER);
	CHECK(life_of(duel, domain::Player::FIRST) == 7500);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 战斗:攻击力 0 的直接攻击不产生战斗伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, zero_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 59;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 0 攻打脸:不产生战斗伤害
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 攻击者在宣言窗口离场时战斗不成立")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, destroy_attacker_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 61;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手盖一张"攻击宣言时破坏攻击方"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == destroy_attacker_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手直接攻击:纪念的窗口里攻击者被破坏,战斗不成立
	advance_to(duel, domain::Phase::BATTLE);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	CHECK(selector.replay_calls == 0);
	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}
