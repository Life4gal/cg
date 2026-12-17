#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 发动怪兽效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, ignition_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	// 效果抽1
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 34);
}

TEST_CASE("flow::Duel 手牌魔法可以发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_spell, plain_spell, plain_spell};
	config.decks[1] = {plain_spell, plain_spell};
	config.hand_size = 1;
	config.seed = 19;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_spell, .index = 0};

	// 目录里给出这条候选且可用
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(activations.size() == 1);
	CHECK(activations.front().available);
	CHECK(std::get<flow::ActivateAction>(activations.front().action).card == *duel.handles().handle_of(source));

	// 手牌魔法:落场 → 发动 → 结算 → 送墓
	const auto top = state::Query{duel.state()}.test_player_board(domain::Player::FIRST).deck_zones.top();
	REQUIRE(top != nullptr);
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	CHECK(state::zone_of(source.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);

	// 效果抽1:手牌仍是1张,卡组少1张
	CHECK(state::zone_of(*top) == domain::Zone::HAND);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 1);
}

TEST_CASE("flow::Duel 手牌陷阱不能直接发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_trap, plain_trap};
	config.decks[1] = {plain_trap, plain_trap};
	config.hand_size = 1;
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_trap, .index = 0};

	CHECK(duel.can_activate(source, effect).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK_FALSE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(source.get()) == domain::Zone::HAND);
	CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());
}

TEST_CASE("flow::Duel B3 盖放陷阱:当回合不能发动,下回合可以")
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

	// 目录给出盖放候选(魔陷列 × 空列数)
	const auto set_entries = duel.expand(flow::CatalogAction::SET_SPELL_TRAP);
	REQUIRE(set_entries.size() == 5);
	CHECK(std::ranges::all_of(set_entries, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));

	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());

	// 里侧在魔陷区
	CHECK(state::zone_of(trap.get()) == domain::Zone::SPELL_TRAP);
	CHECK(state::is_face_down(trap.get()));

	// 当回合不能发动
	CHECK(duel.can_activate(trap, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
	CHECK_FALSE(duel.activate(trap, effect).has_value());

	// 过一手回来:可以发动,翻到表侧,结算后进墓
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	REQUIRE(duel.can_activate(trap, effect).has_value());
	REQUIRE(duel.activate(trap, effect).has_value());

	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel 盖放落点受卡种限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_field_spell, plain_field_spell};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto field_spell = hand_of(duel, domain::Player::FIRST).front();

	// 场地魔法盖在魔陷列:拒绝;盖在场地魔法区:可以
	constexpr domain::Placement column{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	constexpr domain::Placement field_zone{domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE}};

	CHECK(duel.can_set_spell_trap(field_spell, column).error().reason == domain::RejectReason::INVALID_TARGET);
	REQUIRE(duel.can_set_spell_trap(field_spell, field_zone).has_value());

	// 目录里也只给场地魔法区那一条
	const auto set_entries = duel.expand(flow::CatalogAction::SET_SPELL_TRAP);
	REQUIRE(set_entries.size() == 1);
	CHECK(std::get<flow::SetSpellTrapAction>(set_entries.front().action).placement.index() == field_zone.index());
}

TEST_CASE("flow::Duel 手牌场地魔法发动后留场")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_field_spell, plain_field_spell};
	config.decks[1] = {plain_field_spell, plain_field_spell};
	config.hand_size = 1;
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_field_spell, .index = 0};

	REQUIRE(duel.activate(source, effect).has_value());

	// 场地魔法留在场地魔法区,不进墓
	CHECK(state::zone_of(source.get()) == domain::Zone::FIELD_SPELL);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel 发动区域受脚本限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, zone_locked_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	// 效果只能在魔陷区发动,现在是怪兽区
	constexpr dsl::EffectRef effect{.code = zone_locked_monster, .index = 0};
	CHECK(duel.can_activate(source, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
	CHECK_FALSE(duel.activate(source, effect).has_value());

	// 目录里也不给出这一条
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	CHECK(std::ranges::none_of(activations, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));
}

TEST_CASE("flow::Duel 合法动作目录与判定一致")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 抽卡阶段:只能推进
	{
		const auto actions = duel.catalog();
		REQUIRE(actions.size() == 1);
		CHECK(actions.front() == flow::CatalogAction::ADVANCE_PHASE);

		const auto phases = duel.expand(flow::CatalogAction::ADVANCE_PHASE);
		REQUIRE(phases.size() == 1);
		CHECK(phases.front().available);
	}

	advance_to(duel, domain::Phase::MAIN_1);

	// 主阶段:推进 + 通常召唤/盖放 + 反转召唤 + 变更表示 + 发动 + 盖放魔陷
	{
		const auto actions = duel.catalog();
		REQUIRE(actions.size() == 7);
		CHECK(actions[1] == flow::CatalogAction::NORMAL_SUMMON);
		CHECK(actions[2] == flow::CatalogAction::SET_SUMMON);
		CHECK(actions[3] == flow::CatalogAction::FLIP_SUMMON);
		CHECK(actions[4] == flow::CatalogAction::CHANGE_POSITION);
		CHECK(actions[5] == flow::CatalogAction::ACTIVATE);
		CHECK(actions[6] == flow::CatalogAction::SET_SPELL_TRAP);
	}

	// 通常召唤与里侧盖放:各 5张手牌 × 5列,空场全部可用
	{
		constexpr std::array kinds{flow::CatalogAction::NORMAL_SUMMON, flow::CatalogAction::SET_SUMMON};

		auto total = 0uz;
		for (const auto kind: kinds)
		{
			const auto summons = duel.expand(kind);
			REQUIRE(summons.size() == 25);

			const auto setting = kind == flow::CatalogAction::SET_SUMMON;

			for (const auto& entry: summons)
			{
				const auto handle = setting
					                    ? std::get<flow::SetSummonAction>(entry.action).card
					                    : std::get<flow::NormalSummonAction>(entry.action).card;
				const auto column = setting
					                    ? std::get<flow::SetSummonAction>(entry.action).column
					                    : std::get<flow::NormalSummonAction>(entry.action).column;

				const auto card = duel.handles().resolve(handle);
				REQUIRE(card.has_value());

				const auto check = duel.can_normal_summon(*card, column);
				const auto available = check.has_value();

				CAPTURE(std::to_underlying(card->get().code().value_or(domain::CardCode{0})));
				CHECK(available == entry.available);

				if (available)
				{
					total += 1;
				}
				else if (!entry.available)
				{
					REQUIRE(entry.reason.has_value());
					CHECK(entry.reason == check.error().reason);
				}
			}
		}

		CHECK(total == 50);
	}

	// 手牌里的怪兽没有可主动发动的效果
	CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());

	// 召唤之后:同一批候选全部变成"已通常召唤"
	{
		const auto summoned = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

		constexpr std::array kinds{flow::CatalogAction::NORMAL_SUMMON, flow::CatalogAction::SET_SUMMON};

		for (const auto kind: kinds)
		{
			const auto after = duel.expand(kind);
			REQUIRE(after.size() == 20);
			CHECK(std::ranges::none_of(after, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));
		}
	}

	// 战斗阶段:只有直接攻击(对方空场)
	// - 先手第1回合没有战斗阶段,过两手再回到自己回合
	{
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		CHECK(duel.turn().turn_player() == domain::Player::FIRST);

		advance_to(duel, domain::Phase::BATTLE);

		const auto actions = duel.catalog();
		CHECK(std::ranges::find(actions, flow::CatalogAction::DECLARE_ATTACK) != actions.end());

		const auto attacks = duel.expand(flow::CatalogAction::DECLARE_ATTACK);
		REQUIRE(attacks.size() == 1);
		CHECK(attacks.front().available);

		const auto& attack = std::get<flow::DeclareAttackAction>(attacks.front().action);
		CHECK_FALSE(attack.target.has_value());
	}
}

TEST_CASE("flow::Duel 条件判不出来时不把效果当成可用")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {unevaluable_spell, unevaluable_spell};
	config.decks[1] = {unevaluable_spell, unevaluable_spell};
	config.hand_size = 1;
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = unevaluable_spell, .index = 0};

	// 判不出来 != 可用:拒绝,且不给理由留空(UNKNOWN 不是 INFEASIBLE,但结果一样不可发动)
	CHECK_FALSE(duel.can_activate(source, effect).has_value());

	// 目录里仍然是"有这条候选、但不可用"
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(activations.size() == 1);
	CHECK_FALSE(activations.front().available);

	// 发动被拒:不得先落场再失败(代价也不能付)
	CHECK_FALSE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(source.get()) == domain::Zone::HAND);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 1);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
}

TEST_CASE("flow::Duel 一回合一次的效果只能用一次")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, limited_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef effect{.code = limited_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);

	// 快照往返:次数仍在(恢复会作废旧引用,按 handle 重新取)
	const auto handle = duel.handles().handle_of(source);
	REQUIRE(handle.has_value());

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());

	const auto restored = duel.handles().resolve(*handle);
	REQUIRE(restored.has_value());
	const auto card = *restored;

	// 同一回合第二次:次数已到上限
	CHECK_FALSE(duel.can_activate(card, effect).has_value());
	CHECK_FALSE(duel.activate(card, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);

	// 经过对手一个回合后,TURN_PER_CARD 归零
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	CHECK(duel.can_activate(card, effect).has_value());
	REQUIRE(duel.activate(card, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 7);
}

TEST_CASE("flow::Duel 卡名一回合一次跨同名卡生效")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, limited_spell);
	config.decks[1] = make_deck(40, plain_spell);
	config.hand_size = 2;
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);

	constexpr dsl::EffectRef effect{.code = limited_spell, .index = 0};
	const auto first = std::ranges::find_if(
		hand,
		[&](const state::reference_slot_type card) noexcept -> bool
		{
			return duel.can_activate(card, effect).has_value();
		}
	);
	REQUIRE(first != hand.end());
	REQUIRE(duel.activate(*first, effect).has_value());

	// 另一张同名卡:卡名维度已经用过,这次不能再发动
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 2);

	for (const auto card: hand_of(duel, domain::Player::FIRST))
	{
		CHECK_FALSE(duel.can_activate(card, effect).has_value());
		CHECK_FALSE(duel.activate(card, effect).has_value());
	}

	// 下一回合(回合切换清掉 TURN_PER_NAME)可以再用
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto next_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!next_hand.empty());
	CHECK(duel.can_activate(next_hand.front(), effect).has_value());
}

TEST_CASE("flow::Duel B3 手牌速攻魔法在自己回合的阶段窗口发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, quick_spell);
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 3;
	config.seed = 73;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	selector.chain_accepts = 1;
	REQUIRE(duel.initialize().has_value());
	// 先手不通常抽卡,仍有抽卡阶段的快速效果窗口
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 3);
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::STANDBY);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 3);

	// 对方回合不能从手牌发动
	selector.chain_accepts = 0;
	advance_to(duel, domain::Phase::END);
	selector.chain_windows.clear();
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.chain_windows.empty());
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	constexpr dsl::EffectRef effect{.code = quick_spell, .index = 0};
	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 4);

	// 主要阶段:可以发动
	REQUIRE(duel.can_activate(hand.front(), effect).has_value());

	// 战斗阶段的优先权窗口:发动一张(速攻魔法结算后送墓,效果抽 1)
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::BATTLE);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 3);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 4);

	// 主阶段 2 的窗口先空过
	advance_to(duel, domain::Phase::MAIN_2);

	// 结束阶段的窗口也能发动,窗口关闭后不能主动起链
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 4);
	CHECK_FALSE(duel.can_activate(hand_of(duel, config.first).front(), effect).has_value());
}

TEST_CASE("flow::Duel B3 盖放当回合区分通常魔法和速攻魔法")
{
	const Fixture fixture{};
	TestSelector selector{};
	auto code = plain_spell;
	SUBCASE("通常魔法在自己主要阶段发动") {}
	SUBCASE("速攻魔法等到对方抽卡阶段才能响应")
	{
		code = quick_spell;
	}
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, code);
	config.decks[1] = make_deck(3, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = hand_of(duel, config.first).front();
	const dsl::EffectRef effect{.code = code, .index = 0};
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(spell, placement).has_value());
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(entries.size() == 1);
	CHECK(entries.front().available == (code == plain_spell));
	CHECK(duel.can_activate(spell, effect).has_value() == entries.front().available);
	if (code == plain_spell)
	{
		REQUIRE(duel.activate(spell, effect).has_value());
	}
	else
	{
		const auto before = duel.hash();
		CHECK_FALSE(duel.activate(spell, effect).has_value());
		CHECK(duel.hash() == before);
		selector.chain_accepts = 1;
		advance_to(duel, domain::Phase::END);
		CHECK(selector.chain_accepts == 1);
		REQUIRE(duel.advance_phase().has_value());
		CHECK(selector.chain_accepts == 0);
	}
	CHECK(state::zone_of(spell) == domain::Zone::GRAVEYARD);
	CHECK(hand_of(duel, config.first).size() == 1);
}

TEST_CASE("flow::Duel B2 旋风和双龙卷不能选正在发动的自身")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode cyclone{5318639};
	constexpr domain::CardCode twin{43898403};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{cyclone, twin});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	auto spell = cyclone;
	SUBCASE("旋风") {}
	SUBCASE("双龙卷")
	{
		spell = twin;
	}
	flow::DuelConfig config{};
	config.hand_size = spell == cyclone ? 2 : 3;
	config.decks[0] = make_deck(config.hand_size, spell);
	config.decks[1] = config.decks[0];
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, player);
	const auto source = hand.back();
	const auto target = hand.front();
	const dsl::EffectRef effect{.code = spell, .index = 0};
	CHECK_FALSE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.set_spell_trap(target, domain::SpellTrapPlacement{.column = domain::FieldColumn::C5, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	const auto before = duel.hash();
	REQUIRE(duel.can_activate(source, effect).has_value());
	CHECK(selector.calls == 0);
	CHECK(duel.hash() == before);
	const auto activated = duel.activate(source, effect);
	REQUIRE(activated.has_value());
	CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
	CHECK(target.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK(selector.calls == (spell == cyclone ? 1 : 2));
}

TEST_CASE("flow::Duel B2 拒绝非法响应后仍结算已成立的前环")
{
	constexpr auto response = quick_spell;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, weak_defense_monster, damage_spell});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = {damage_spell, response, weak_defense_monster, weak_defense_monster};
	config.decks[1] = make_deck(config.hand_size, weak_defense_monster);
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto hand = hand_of(duel, config.first);
	const auto spell = std::ranges::find_if(hand,
	                                        [](const auto card) noexcept -> bool
	                                        {
		                                        return card.get().code() == damage_spell;
	                                        });
	REQUIRE(spell != hand.end());
	selector.chain_accepts = 1;
	selector.invalid_chain_index = true;
	const auto result = duel.activate(*spell, {.code = damage_spell, .index = 0});
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(life_of(duel, domain::Player::SECOND) == config.life_points - 1000);
	CHECK(state::zone_of(*spell) == domain::Zone::GRAVEYARD);
	hand.erase(spell);
	CHECK(hand_of(duel, config.first) == hand);
	CHECK(zone_count(duel, config.first, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel 里侧表示的怪兽不能发动效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, ignition_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 101;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 第一回合:盖放
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	REQUIRE(state::is_face_down(monster.get()));

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};

	// 里侧:不能发动
	CHECK_FALSE(duel.can_activate(monster, effect).has_value());

	// 过掉双方回合,反转召唤后可以发动
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(state::is_face_up(monster.get()));
	CHECK(duel.can_activate(monster, effect).has_value());
}

TEST_CASE("flow::Duel B3 场地魔法盖放当回合即可发动并留场")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_field_spell);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 103;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 第一回合:盖放场地魔法
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement field_slot{domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(spell, field_slot).has_value());
	CHECK(state::is_face_down(spell.get()));

	SUBCASE("盖放当回合发动") {}
	SUBCASE("下个自己回合发动")
	{
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}

	constexpr dsl::EffectRef effect{.code = plain_field_spell, .index = 0};
	REQUIRE(duel.activate(spell, effect).has_value());

	CHECK(state::zone_of(spell.get()) == domain::Zone::FIELD_SPELL);
	CHECK(state::is_face_up(spell.get()));
}

TEST_CASE("flow::Duel B3 里侧陷阱不能以诱发效果入链")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 手牌恰好两张:一张怪兽 + 一张陷阱
	config.decks[0] = {plain_monster, summon_trigger_trap};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 2;
	config.seed = 107;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);

	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_trigger_trap;
		}
	);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(trap != hand.end());
	REQUIRE(monster != hand.end());

	// 召唤成功时,里侧陷阱的诱发效果不能入链抽卡
	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	CHECK(state::zone_of(trap->get()) == domain::Zone::SPELL_TRAP);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 0);
}

TEST_CASE("flow::Duel 效果被无效后仍可发动,但结算什么都不做")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {negate_effects_spell, negate_effects_spell, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 5;
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == disabled_effect_monster;
		}
	);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == negate_effects_spell;
		}
	);
	REQUIRE(monster != hand.end());
	REQUIRE(spell != hand.end());

	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef monster_effect{.code = disabled_effect_monster, .index = 0};
	constexpr dsl::EffectRef spell_effect{.code = negate_effects_spell, .index = 0};

	// 无效化
	REQUIRE(duel.activate(*spell, spell_effect).has_value());
	CHECK(query.effects_negated(monster->get()));

	// 发动本身仍然允许(无效的是效果,不是发动)
	CHECK(duel.can_activate(*monster, monster_effect).has_value());

	// 但结算什么都不做:手牌不变
	const auto hand_before = zone_count(duel, domain::Player::FIRST, domain::Zone::HAND);
	REQUIRE(duel.activate(*monster, monster_effect).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == hand_before);
}

TEST_CASE("flow::Duel 不能发动效果时被拒")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {cannot_activate_spell, cannot_activate_spell, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 5;
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == disabled_effect_monster;
		}
	);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == cannot_activate_spell;
		}
	);
	REQUIRE(monster != hand.end());
	REQUIRE(spell != hand.end());

	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef monster_effect{.code = disabled_effect_monster, .index = 0};
	constexpr dsl::EffectRef spell_effect{.code = cannot_activate_spell, .index = 0};

	REQUIRE(duel.can_activate(*monster, monster_effect).has_value());
	REQUIRE(duel.activate(*spell, spell_effect).has_value());

	CHECK(query.cannot_activate_effects(monster->get()));

	const auto rejected = duel.can_activate(*monster, monster_effect);
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
}
