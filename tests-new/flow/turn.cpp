#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 初始化")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 1234;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};

	REQUIRE(duel.initialize().has_value());
	CHECK(duel.initialized());
	CHECK_FALSE(duel.outcome().has_value());

	CHECK(duel.turn().turn_player() == domain::Player::FIRST);
	CHECK(duel.turn().phase() == domain::Phase::DRAW);
	CHECK(duel.turn().is_first_turn());

	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		CHECK(hand_of(duel, player).size() == 5);
		CHECK(zone_count(duel, player, domain::Zone::DECK) == 35);
		CHECK(life_of(duel, player) == 8000);
	}

	CHECK(duel.handles().size() == 80);

	// 重复初始化被拒绝
	CHECK(duel.initialize().error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel C3 链后与请求退出阶段时的优先权")
{
	const Fixture fixture{};
	class PhaseSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			CHECK_FALSE(duel->can_advance_phase().has_value());
			return TestSelector::choose_chain(decision);
		}
	};
	PhaseSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(12, plain_trap);
	config.decks[1] = make_deck(12, quick_spell);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, config.first).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	SUBCASE("无新事件的链后由回合玩家先响应,放过后对方可以另起连锁")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		auto snapshot = duel.snapshot();
		const auto handle = duel.handles().handle_of(hand_of(duel, domain::Player::SECOND).front());
		REQUIRE(handle.has_value());
		snapshot.state.cards.at(*handle).code = lingering_attack_monster;
		REQUIRE(duel.restore(snapshot).has_value());
		const auto monster = duel.handles().resolve(*handle);
		REQUIRE(monster.has_value());
		REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		// 加攻击力不产生事件。先放过原链的两次响应,再放过链后自己的快速效果
		selector.chain_passes = 3;
		selector.chain_accepts = 1;
		REQUIRE(duel.activate(*monster, {.code = lingering_attack_monster, .index = 0}).has_value());
		REQUIRE(selector.chain_windows.size() == 7);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1, 0, 0, 1, 1, 0});
		REQUIRE_FALSE(selector.chain_windows[2].empty());
		CHECK(selector.chain_windows[2].front().effect.code == quick_spell);
		REQUIRE(selector.chain_windows[3].size() == 1);
		CHECK(selector.chain_windows[3].front().effect.code == plain_trap);
		CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == 1);
	}

	SUBCASE("盖放魔陷与改变表示形式后由回合玩家先响应")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		const auto card = hand_of(duel, domain::Player::SECOND).front();
		SUBCASE("盖放速攻魔法")
		{
			REQUIRE(duel.set_spell_trap(card, placement).has_value());
		}
		SUBCASE("表侧攻击变更为表侧守备")
		{
			auto snapshot = duel.snapshot();
			const auto handle = duel.handles().handle_of(card);
			REQUIRE(handle.has_value());
			auto& monster = snapshot.state.cards.at(*handle);
			monster.code = plain_monster;
			monster.placement = domain::MonsterPlacement{.column = main_phase_column(), .position = domain::Position::FACE_UP_ATTACK};
			REQUIRE(duel.restore(snapshot).has_value());
			REQUIRE(duel.change_position(*duel.handles().resolve(*handle), domain::Position::FACE_UP_DEFENSE).has_value());
		}
		REQUIRE(selector.chain_windows.size() == 2);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 0});
		REQUIRE_FALSE(selector.chain_windows.front().empty());
		CHECK(selector.chain_windows.front().front().effect.code == quick_spell);
		REQUIRE(selector.chain_windows.back().size() == 1);
		CHECK(selector.chain_windows.back().front().effect.code == plain_trap);
	}

	SUBCASE("主要阶段1直接结束只询问退出和结束阶段的响应")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		selector.chain_windows.clear();
		const auto before = duel.hash();
		const auto rejected = duel.advance_phase(domain::Phase::MAIN_2);
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::WRONG_PHASE);
		CHECK(duel.hash() == before);
		CHECK(selector.chain_windows.empty());

		REQUIRE(duel.advance_phase(domain::Phase::END).has_value());
		CHECK(duel.turn().phase() == domain::Phase::END);
		REQUIRE(selector.chain_windows.size() == 3);
		CHECK(selector.chain_windows[0].at(0).source == trap);
		CHECK(selector.chain_windows[1].at(0).effect.code == quick_spell);
		CHECK(selector.chain_windows[2].at(0).source == trap);
	}

	SUBCASE("请求退出时返回非法响应,保留阶段和原盖卡")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		selector.invalid_chain_index = true;
		selector.chain_accepts = 1;
		const auto before = duel.hash();
		const auto result = duel.advance_phase();
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
		CHECK(duel.hash() == before);
		CHECK(state::is_face_down(trap));
		CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
	}

	SUBCASE("请求退出阶段时对方发动,处理后仍在原阶段")
	{
		auto phase = domain::Phase::MAIN_1;
		std::optional<domain::Phase> destination;
		SUBCASE("主要阶段 1") {}
		SUBCASE("主要阶段 1 请求直接结束,对方响应后改选战斗")
		{
			destination = domain::Phase::END;
		}
		SUBCASE("战斗阶段")
		{
			phase = domain::Phase::BATTLE;
		}
		SUBCASE("主要阶段 2")
		{
			phase = domain::Phase::MAIN_2;
		}
		advance_to(duel, phase);
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		selector.chain_accepts = 1;
		REQUIRE(duel.advance_phase(destination).has_value());
		CHECK(duel.turn().phase() == phase);
		CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
		REQUIRE(selector.chain_windows.size() == 4);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 1, 1, 0});
		REQUIRE(selector.chain_windows.front().size() == 1);
		CHECK(selector.chain_windows.front().front().source == trap);
		// 对方发动后回合玩家可以连锁,结算后又由回合玩家先响应
		for (const auto index: {1, 3})
		{
			REQUIRE_FALSE(selector.chain_windows[index].empty());
			CHECK(selector.chain_windows[index].front().effect.code == quick_spell);
		}
		const auto next = duel.turn().next_phase();
		REQUIRE(next.has_value());
		REQUIRE(duel.advance_phase().has_value());
		CHECK(duel.turn().phase() == *next);
	}
}

TEST_CASE("flow::Duel C3 请求退出主要阶段时对方发动陷阱决胜,不再推进阶段")
{
	constexpr domain::CardCode damage{70500043};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.life_points = 1000;
	config.decks[0] = make_deck(8, damage);
	config.decks[1] = make_deck(8, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_accepts = 1;
	REQUIRE(duel.advance_phase().has_value());
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == config.first);
	CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
}

TEST_CASE("flow::Duel C3 结束阶段效果处理后才按最终手牌数调整")
{
	constexpr domain::CardCode cyclone{5318639};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, end_phase_trap, plain_spell, cyclone});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(14, plain_monster);
	config.decks[1] = make_deck(14, plain_monster);
	bool draw = true;
	SUBCASE("六张时发动结束阶段陷阱抽一张") {}
	SUBCASE("七张时从手牌发动旋风破坏盖卡")
	{
		draw = false;
	}
	// 从手牌中取一张预置为已盖放的魔陷
	config.hand_size = draw ? 7 : 8;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	auto& backrow = snapshot.state.cards.at(*duel.handles().handle_of(hand.front()));
	backrow.code = draw ? end_phase_trap : plain_spell;
	backrow.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	if (!draw)
	{
		snapshot.state.cards.at(*duel.handles().handle_of(hand.back())).code = cyclone;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(hand_of(duel, config.first).size() == (draw ? 6 : 7));
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == (draw ? 7 : 6));
	CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == (draw ? 1 : 2));
	REQUIRE(duel.advance_phase().has_value());
	CHECK(hand_of(duel, config.first).size() == 6);
	CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == 2);
}

TEST_CASE("flow::Duel C3 调整手牌时弃掉白石")
{
	constexpr domain::CardCode legend{79814787};
	constexpr domain::CardCode ancient{71039903};
	auto stone = legend;
	SUBCASE("传说的白石必发检索后再次调整") {}
	SUBCASE("太古的白石不能在手牌调整后发动")
	{
		stone = ancient;
	}
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, quick_spell});
	REQUIRE(cards.has_value());
	class StoneSelector final : public TestSelector
	{
	public:
		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			for (const auto card: decision.candidates)
			{
				if (card.get().code() == domain::CardCode{79814787} || card.get().code() == domain::CardCode{71039903})
				{
					return execution::Group{state::reference_slots_type{card}};
				}
			}
			return TestSelector::select_cards(decision);
		}
	};
	StoneSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	config.hand_size = 7;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	snapshot.state.cards.at(*duel.handles().handle_of(hand.front())).code = stone;
	snapshot.state.cards.at(*duel.handles().handle_of(hand.back())).code = quick_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	selector.chain_lengths.clear();
	selector.chain_windows.clear();
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	CHECK(hand_of(duel, config.first).size() == 6);
	if (stone == ancient)
	{
		CHECK(selector.chain_windows.empty());
		CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 3);
		const auto grave = state::Query{duel.state()}.collect_zone_card(config.first, domain::Zone::GRAVEYARD);
		REQUIRE(grave.size() == 1);
		CHECK(grave.front().get().code() == ancient);
		return;
	}
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 2);
	// 允许连锁白石,处理完不再空链询问速攻魔法
	CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1});
	REQUIRE(selector.chain_windows.size() == 2);
	REQUIRE(selector.chain_windows.back().size() == 1);
	CHECK(selector.chain_windows.back().front().effect.code == quick_spell);
	const auto grave = state::Query{duel.state()}.collect_zone_card(config.first, domain::Zone::GRAVEYARD);
	REQUIRE(grave.size() == 2);
	for (const auto card: grave)
	{
		CHECK(card.get().move_provenance().reason.contains(domain::Reason::RULE));
		CHECK(card.get().move_provenance().reason.contains(domain::Reason::DISCARD));
	}
}

TEST_CASE("flow::Duel C3 结束阶段手牌调整")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.hand_size = 7;
	config.seed = 1234;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};

	REQUIRE(duel.initialize().has_value());
	REQUIRE(hand_of(duel, domain::Player::FIRST).size() == 7);

	// 进入结束阶段时还不调整,结束回合前才弃掉超过 6 张的部分
	advance_to(duel, domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == 7);
	selector.decline_selection = true;
	CHECK_FALSE(duel.advance_phase().has_value());
	CHECK(duel.turn().phase() == domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == 7);
	selector.decline_selection = false;
	REQUIRE(duel.advance_phase().has_value());

	CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 33);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 8);

	// 对手回合的调整不影响自己:对手抽 1 后 8 张,自己结束阶段弃 2
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	CHECK(hand_of(duel, domain::Player::SECOND).size() == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 2);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 7);
}

TEST_CASE("flow::HandleTable 边界转换")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	config.seed = 42;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!hand.empty());

	const auto card = hand.front();
	const auto handle = duel.handles().handle_of(card);
	REQUIRE(handle.has_value());

	const auto resolved = duel.handles().resolve(*handle);
	REQUIRE(resolved.has_value());
	CHECK(&resolved->get() == &card.get());

	CHECK_FALSE(duel.handles().resolve(flow::Handle{flow::Handle::invalid}).has_value());
	CHECK_FALSE(duel.handles().resolve(flow::Handle{10000}).has_value());
}

TEST_CASE("flow::Turn 第一回合阶段顺序与回合切换")
{
	flow::Turn turn{domain::Player::FIRST};

	REQUIRE(turn.is_first_turn());
	CHECK(turn.turn_player() == domain::Player::FIRST);
	CHECK(turn.phase() == domain::Phase::DRAW);

	// 第一回合:抽卡 → 准备 → 主要1 → 结束(无战斗阶段)
	const auto first_order = turn.available_phase_order();
	REQUIRE(first_order.size() == 4);
	CHECK(first_order[2] == domain::Phase::MAIN_1);
	CHECK(first_order[3] == domain::Phase::END);

	REQUIRE(turn.advance_phase());
	REQUIRE(turn.advance_phase());
	CHECK(std::ranges::equal(turn.next_phases(), std::array{domain::Phase::END}));
	CHECK_FALSE(turn.advance_phase(domain::Phase::BATTLE));
	CHECK(turn.phase() == domain::Phase::MAIN_1);
	REQUIRE(turn.advance_phase());
	CHECK(turn.phase() == domain::Phase::END);
	CHECK(turn.next_phases().empty());
	CHECK_FALSE(turn.advance_phase());

	REQUIRE(turn.end_turn());
	CHECK(turn.turn_player() == domain::Player::SECOND);
	CHECK_FALSE(turn.is_first_turn());
	CHECK(turn.phase() == domain::Phase::DRAW);
	CHECK(turn.available_phase_order().size() == 6);

	REQUIRE(turn.advance_phase());
	REQUIRE(turn.advance_phase());
	CHECK(std::ranges::equal(turn.next_phases(), std::array{domain::Phase::BATTLE, domain::Phase::END}));
	CHECK_FALSE(turn.advance_phase(domain::Phase::MAIN_2));
	CHECK(turn.phase() == domain::Phase::MAIN_1);
	REQUIRE(turn.advance_phase(domain::Phase::END));
	CHECK(turn.phase() == domain::Phase::END);
}

TEST_CASE("flow::Duel 双方起手从洗切后的卡组顶部抽取")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, ignition_monster, plain_spell, tribute_monster, plain_trap};
	config.decks[1] = config.decks[0];
	config.hand_size = 0;
	config.seed = 5;

	flow::Duel shuffled{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(shuffled.initialize().has_value());

	config.hand_size = 2;
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto code_of = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};

	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		const auto& before = state::Query{shuffled.state()}.test_player_board(player).deck_zones;
		const auto& after = state::Query{duel.state()}.test_player_board(player).deck_zones;
		REQUIRE(before.size() == 5);
		CHECK(std::ranges::is_permutation(hand_of(duel, player), before.select_all().last(config.hand_size), {}, code_of, code_of));
		CHECK(std::ranges::equal(after.select_all(), before.select_all().first(before.size() - config.hand_size), {}, code_of, code_of));
	}
}

TEST_CASE("flow::Duel 抽卡阶段与卡组耗尽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 5;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手第一回合不抽卡
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);

	// 结束先手回合 → 后手回合入场抽 1
	advance_to(duel, domain::Phase::END);
	const auto top = state::Query{duel.state()}.test_player_board(domain::Player::SECOND).deck_zones.top();
	REQUIRE(top != nullptr);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	CHECK(state::zone_of(*top) == domain::Zone::HAND);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 34);

	// 卡组耗尽:手牌抽完后卡组为空,再进入抽卡阶段即判负
	flow::DuelConfig exhausted{};
	exhausted.decks[0] = {plain_monster};
	exhausted.decks[1] = {plain_monster};
	exhausted.hand_size = 1;
	exhausted.seed = 11;

	flow::Duel short_duel{fixture.cards(), execution::DecisionDriver{selector.wait}, exhausted};
	REQUIRE(short_duel.initialize().has_value());
	CHECK(zone_count(short_duel, domain::Player::FIRST, domain::Zone::DECK) == 0);

	// 先手结束 → 后手抽卡阶段:卡组为空 → 先手胜
	advance_to(short_duel, domain::Phase::END);
	REQUIRE(short_duel.advance_phase().has_value());
	REQUIRE(short_duel.outcome().has_value());
	CHECK_FALSE(short_duel.outcome()->is_draw());
	CHECK(short_duel.outcome()->winner == domain::Player::FIRST);
	CHECK(short_duel.outcome()->reason == domain::WinReason::DECK_OUT);
}

TEST_CASE("flow::Duel 准备阶段开启时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, standby_draw_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 19;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 抽牌阶段的抽卡已经结算完,这里只观察"进入准备阶段"这一次触发
	const auto deck_before = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);

	advance_to(duel, domain::Phase::STANDBY);

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == deck_before - 1);
}

TEST_CASE("flow::Priority 连续放弃")
{
	// 发起者先持有优先权;双方连续放弃才关闭
	flow::Priority priority{domain::Player::FIRST};

	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.holder_player() == domain::Player::FIRST);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder() == flow::Priority::Role::RESPONDER);
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.both_passed());

	// 发起者发动:对方接手成为新的发起者,角色重新锚定
	priority.transfer();
	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder_player() == domain::Player::FIRST);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK(priority.both_passed());

	// 起点不是回合玩家也一样
	flow::Priority response{domain::Player::SECOND};

	response.pass();
	CHECK_FALSE(response.both_passed());

	response.pass();
	CHECK(response.both_passed());
}

TEST_CASE("flow::Duel 对手在我方结束阶段获得优先权")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, end_phase_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 71;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:直接结束
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖一张"结束阶段可发动"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == end_phase_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手回合的结束阶段:回合玩家先放弃优先权,对手于是能发动盖放的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand_before = zone_count(duel, domain::Player::SECOND, domain::Zone::HAND);

	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);

	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == second_hand_before + 1);
}
