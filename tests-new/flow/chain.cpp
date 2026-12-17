#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 连锁:对手用反击陷阱无效发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {counter_trap, counter_trap, counter_trap};
	config.decks[1] = {ignition_monster, ignition_monster, ignition_monster};
	config.hand_size = 1;
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:盖一张反击陷阱,结束回合
	advance_to(duel, domain::Phase::MAIN_1);

	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤怪兽并发动启动效果(1速)
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	// 要求已有上一环的反击陷阱不能在空链上发动
	CHECK(std::ranges::all_of(selector.chain_windows, [](const auto& choices) noexcept -> bool { return choices.empty(); }));
	selector.chain_windows.clear();
	selector.chain_lengths.clear();

	const auto hand_before = hand_of(duel, domain::Player::SECOND).size();

	// 对手(先手)选择用反击陷阱连锁
	selector.chain_accepts = 1;

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.activate(monster, effect).has_value());

	// 连锁窗口:先给对手(先手),候选里只有那张反击陷阱
	REQUIRE(!selector.chain_windows.empty());
	REQUIRE(selector.chain_windows.front().size() == 1);
	REQUIRE(selector.chain_lengths.size() == 3);
	CHECK(selector.chain_lengths[0] == 1);
	CHECK(selector.chain_lengths[1] == 2);
	CHECK(selector.chain_lengths[2] == 2);
	CHECK(selector.chain_windows.back().empty());

	// 逆序结算:反击陷阱先把启动效果的发动无效并破坏,抽卡不生效
	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == hand_before);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 激流葬只在本次召唤成功的响应窗口出现")
{
	constexpr domain::CardCode torrential{53582587};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{torrential, trigger_monster, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, torrential);
	config.hand_size = 1;
	auto code = trigger_monster;
	auto respond = true;
	SUBCASE("连锁召唤成功时发动的怪兽效果") {}
	SUBCASE("放过诱发链后不能再次响应同一次召唤")
	{
		respond = false;
	}
	SUBCASE("没有诱发效果时从空链发动")
	{
		code = plain_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::SECOND).front();
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = respond ? 1 : 0;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	const auto offered = [](const auto& choices) noexcept -> bool
	{
		return !choices.empty();
	};
	REQUIRE(std::ranges::count_if(selector.chain_windows, offered) == 1);
	const auto found = std::ranges::find_if(selector.chain_windows, offered);
	REQUIRE(found->size() == 1);
	CHECK(found->front().source == trap);
	CHECK(found->front().effect.code == torrential);
	CHECK(selector.chain_lengths[found - selector.chain_windows.begin()] == (code == trigger_monster ? 1 : 0));
	CHECK(state::zone_of(trap) == (respond ? domain::Zone::GRAVEYARD : domain::Zone::SPELL_TRAP));
	CHECK(state::zone_of(monster) == (respond ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
	CHECK(hand_of(duel, domain::Player::SECOND).size() == (code == trigger_monster ? 2 : 1));
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 C1 上级召唤结果确定后处理祭品自身的送墓诱发")
{
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{self_loop_monster, external_tribute_monster, plain_monster, judgment, summon_negate_trap});
	REQUIRE(cards.has_value());
	auto response = judgment;
	auto setting = false;
	auto negate = false;
	SUBCASE("召唤成功") {}
	SUBCASE("解放后盖放")
	{
		setting = true;
	}
	SUBCASE("神之宣告无效并破坏")
	{
		negate = true;
	}
	SUBCASE("只无效召唤")
	{
		negate = true;
		response = summon_negate_trap;
	}
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = {self_loop_monster, self_loop_monster, external_tribute_monster, external_tribute_monster};
	config.decks[1] = {plain_monster, plain_monster, response, response};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto tribute = std::ranges::find(hand, self_loop_monster, code);
	const auto high = std::ranges::find(hand, external_tribute_monster, code);
	REQUIRE(tribute != hand.end());
	REQUIRE(high != hand.end());
	REQUIRE(duel.normal_summon(*tribute, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto other = hand_of(duel, domain::Player::SECOND);
	const auto monster = std::ranges::find(other, plain_monster, code);
	const auto trap = std::ranges::find(other, response, code);
	REQUIRE(monster != other.end());
	REQUIRE(trap != other.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = negate ? 1 : 0;
	REQUIRE(duel.tribute_summon(*high, domain::FieldColumn::C2, setting, std::array{*tribute, *monster}).has_value());
	if (!setting)
	{
		REQUIRE(!selector.chain_windows.empty());
		REQUIRE(selector.chain_windows.front().size() == 1);
		CHECK(selector.chain_windows.front().front().source == *trap);
		CHECK(selector.chain_lengths.front() == 0);
	}
	CHECK(std::ranges::count_if(selector.chain_windows, [](const auto& choices) noexcept -> bool { return !choices.empty(); }) == (setting ? 0 : 1));
	CHECK(duel.snapshot().normal_summoned);
	CHECK(state::zone_of(*monster) == domain::Zone::GRAVEYARD);
	CHECK(monster->get().move_provenance().reason.contains(domain::Reason::RELEASE));
	CHECK(life_of(duel, domain::Player::SECOND) == (negate && response == judgment ? 4000 : 8000));
	if (negate)
	{
		const auto reason = high->get().move_provenance().reason;
		CHECK(reason.contains(domain::Reason::RULE) == (response == summon_negate_trap));
		CHECK(reason.contains(domain::Reason::DESTROY) == (response == judgment));
	}
	else
	{
		CHECK(state::is_face_down(*high) == setting);
	}
	CHECK(state::zone_of(*high) == (negate ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
	CHECK(state::zone_of(*tribute) == domain::Zone::MONSTER);
	CHECK(life_of(duel, domain::Player::FIRST) == 9000);
}

TEST_CASE("flow::Duel B1 以同一次伤害的玩家和数值检查对象、支付和结算")
{
	constexpr domain::CardCode damages{70500042};
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage_watcher, damages, response});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	SUBCASE("只有玩家一的场上有对象") {}
	SUBCASE("只有玩家二的场上有对象")
	{
		config.first = domain::Player::SECOND;
	}
	const auto defender = config.first;
	const auto caster = domain::opponent_of(defender);
	config.decks[std::to_underlying(defender)] = {damage_watcher, damage_watcher, response, response};
	config.decks[std::to_underlying(caster)] = make_deck(5, damages);
	config.hand_size = 3;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, defender);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto monster = std::ranges::find(hand, damage_watcher, code);
	const auto trap = std::ranges::find(hand, response, code);
	REQUIRE(monster != hand.end());
	REQUIRE(trap != hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	CHECK_FALSE(duel.can_activate(*monster, {.code = damage_watcher, .index = 0}).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 一次处理让双方各受1000伤害。只有先手场上有可选对象,第三个效果要求300伤害
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	const auto spell = hand_of(duel, caster).front();
	REQUIRE(duel.activate(spell, {.code = damages, .index = 0}).has_value());
	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 2);
	CHECK(found->front().effect.index == 0);
	CHECK(found->back().effect.index == 1);
	CHECK(selector.calls == 1);
	CHECK(life_of(duel, defender) == 6000);
	CHECK(life_of(duel, caster) == 8000);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 召唤诱发抽卡后,下一轮响应看到抽卡事件")
{
	constexpr domain::CardCode watcher{70500041};
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{watcher, trigger_monster, response});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = {watcher, response};
	config.decks[1] = make_deck(5, trigger_monster);
	config.hand_size = 2;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);
	const auto monster = hand.front().get().code() == watcher ? hand.front() : hand.back();
	const auto trap = hand.front().get().code() == response ? hand.front() : hand.back();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 通常抽卡已处理完。只观察召唤成功引发的两轮诱发链
	const auto before = life_of(duel, domain::Player::SECOND);
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::SECOND).front(), main_phase_column(), false).has_value());
	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 1);
	CHECK(found->front().effect.index == 3);
	CHECK(life_of(duel, domain::Player::SECOND) == before + 11 + 200);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 没有抽卡诱发效果时也可直接响应本次抽卡")
{
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, plain_spell, trigger_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = {response};
	config.hand_size = 1;
	auto code = plain_spell;
	bool normal_draw = false;
	SUBCASE("通常抽卡")
	{
		normal_draw = true;
	}
	SUBCASE("主动发动魔法抽卡") {}
	SUBCASE("召唤成功的诱发链抽卡")
	{
		code = trigger_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	if (!normal_draw)
	{
		// 放过通常抽卡,只响应主要阶段这次效果抽卡
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}

	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = 1;
	if (normal_draw)
	{
		REQUIRE(duel.advance_phase().has_value());
	}
	else
	{
		const auto card = hand_of(duel, domain::Player::SECOND).front();
		if (code == trigger_monster)
		{
			REQUIRE(duel.normal_summon(card, main_phase_column(), false).has_value());
		}
		else
		{
			REQUIRE(duel.activate(card, {.code = code, .index = 0}).has_value());
		}
	}

	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 1);
	CHECK(found->front().effect.index == 3);
	CHECK(selector.chain_lengths[found - selector.chain_windows.begin()] == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == 8200);
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 无效效果并破坏只处理仍关联的来源卡")
{
	constexpr domain::CardCode response{70500055};
	constexpr domain::CardCode protected_spell{70500054};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, protected_spell, quick_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, response);
	config.hand_size = 1;
	auto code = quick_spell;
	SUBCASE("速攻魔法被破坏,不抽卡也不再因规则送墓") {}
	SUBCASE("支付代价时来源卡回到牌组,无效效果但不破坏")
	{
		code = protected_spell;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	const auto before = duel.hash();
	const auto invalid = duel.activate(source, {.code = code == quick_spell ? protected_spell : quick_spell, .index = 0});
	REQUIRE_FALSE(invalid.has_value());
	CHECK(invalid.error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(duel.hash() == before);
	if (code == protected_spell)
	{
		REQUIRE(duel.activate(source, {.code = code, .index = 0}).has_value());
	}
	const auto life = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	const dsl::EffectRef effect{.code = code, .index = static_cast<dsl::EffectRef::index_type>(code == protected_spell ? 2 : 0)};
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(source) == (code == protected_spell ? domain::Zone::DECK : domain::Zone::GRAVEYARD));
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::DESTROY) == (code == quick_spell));
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 1);
	CHECK(life_of(duel, domain::Player::SECOND) == life);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 神之宣告:只直接响应魔陷卡片发动,保护发动不阻止连锁")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode protected_spell{70500052};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, protected_spell, plain_field_spell, ignition_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, judgment);
	config.hand_size = 1;
	auto code = protected_spell;
	auto effect_only = false;
	SUBCASE("发动受保护的场地魔法") {}
	SUBCASE("普通场地魔法")
	{
		code = plain_field_spell;
	}
	SUBCASE("场地魔法的效果发动")
	{
		effect_only = true;
	}
	SUBCASE("怪兽的起动效果")
	{
		code = ignition_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	if (code == ignition_monster)
	{
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	}
	if (effect_only)
	{
		REQUIRE(duel.activate(source, {.code = code, .index = 0}).has_value());
	}
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	const dsl::EffectRef effect{.code = code, .index = static_cast<std::uint8_t>(effect_only)};
	REQUIRE(duel.activate(source, effect).has_value());
	REQUIRE(!selector.chain_windows.empty());
	if (code == ignition_monster || effect_only)
	{
		CHECK(selector.chain_windows.front().empty());
		CHECK(life_of(duel, domain::Player::FIRST) == 8000);
		return;
	}
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().effect.index == 1);
	CHECK(life_of(duel, domain::Player::FIRST) == 4000);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	if (code == plain_field_spell)
	{
		CHECK(state::zone_of(source.get()) == domain::Zone::GRAVEYARD);
		CHECK(source.get().move_provenance().reason.contains(domain::Reason::DESTROY));
		CHECK(hand_of(duel, domain::Player::SECOND).size() == 1);
		return;
	}
	CHECK(state::zone_of(source.get()) == domain::Zone::FIELD_SPELL);
	CHECK(life_of(duel, domain::Player::SECOND) == 8100);
	CHECK_FALSE(duel.can_activate(source, {.code = code, .index = 0}).has_value());
}

TEST_CASE("flow::Duel B4 神之宣告连锁雷破,保留弃牌代价并按剩余 LP 取整")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode break_trap{4178474};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, break_trap});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = make_deck(3, break_trap);
	config.life_points = 125;
	SUBCASE("125 LP 支付 62") {}
	SUBCASE("1 LP 支付后仍有 1 LP")
	{
		config.life_points = 1;
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	const auto counter = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.set_spell_trap(counter, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(hand.size() == 2);
	const auto trap = hand.front();
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.chain_windows.empty());

	// 第三回合抽卡后,雷破丢弃手牌并指定唯一的盖卡,被指定的神之宣告连锁
	selector.chain_accepts = 2;
	REQUIRE(duel.advance_phase().has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	REQUIRE(selector.chain_windows[0].size() == 1);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_lengths[0] == 0);
	CHECK(selector.chain_windows[0].front().source == trap);
	CHECK(selector.chain_windows[0].front().speed == domain::EffectSpeed::QUICK);
	CHECK(selector.chain_lengths[1] == 1);
	CHECK(selector.chain_windows[1].front().source == counter);
	CHECK(selector.chain_windows[1].front().effect.index == 1);
	CHECK(selector.chain_windows[1].front().speed == domain::EffectSpeed::COUNTER);
	CHECK(life_of(duel, domain::Player::FIRST) == (config.life_points == 125 ? 63 : 1));
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(state::zone_of(hand.back()) == domain::Zone::GRAVEYARD);
	CHECK(hand.back().get().move_provenance().reason.contains(domain::Reason::COST));
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
	CHECK(trap.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(state::zone_of(counter) == domain::Zone::GRAVEYARD);
	CHECK(counter.get().move_provenance().reason.contains(domain::Reason::RULE));
}

TEST_CASE("flow::Duel B4 神之宣告不能越过怪兽效果响应先前的魔法发动")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode negator{70500053};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, negator, damage_spell});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {negator, judgment};
	config.decks[1] = make_deck(3, damage_spell);
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto monster = hand.front().get().code() == negator ? hand.front() : hand.back();
	const auto trap = hand.front().get().code() == judgment ? hand.front() : hand.back();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = 1;
	const auto spell = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.activate(spell, {.code = damage_spell, .index = 0}).has_value());
	REQUIRE(selector.chain_windows.size() >= 3);
	REQUIRE(selector.chain_windows.front().size() == 2);
	CHECK(selector.chain_windows.front().front().source == monster);
	CHECK(selector.chain_windows.front().back().source == trap);
	CHECK(selector.chain_lengths[2] == 2);
	CHECK(std::ranges::none_of(selector.chain_windows[2], [trap](const auto& choice) noexcept -> bool { return choice.source == trap; }));
	CHECK(state::is_face_down(trap));
	CHECK(life_of(duel, config.first) == config.life_points);
}

TEST_CASE("flow::Duel B4 龙之灵庙只在发动被无效时撤回同名次数")
{
	constexpr domain::CardCode shrine{41620959};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode disable{70500055};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon, judgment, disable});
	REQUIRE(cards.has_value());
	auto response = judgment;
	SUBCASE("神之宣告无效发动") {}
	SUBCASE("仅无效效果")
	{
		response = disable;
	}
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(3, response);
	config.decks[1] = {shrine, shrine, shrine, dragon, dragon, dragon};
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr auto player = domain::Player::SECOND;
	// 固定后手的三张手牌为灵庙、牌组为青眼,不依赖洗牌顺序
	auto snapshot = duel.snapshot();
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (card.owner == player)
		{
			card.code = std::holds_alternative<domain::HandPlacement>(card.placement) ? shrine : dragon;
		}
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto spells = hand_of(duel, player);
	REQUIRE(spells.size() == 3);
	constexpr dsl::EffectRef effect{.code = shrine, .index = 0};
	selector.chain_accepts = 1;
	REQUIRE(duel.activate(spells.front(), effect).has_value());
	CHECK(spells.front().get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(zone_count(duel, player, domain::Zone::DECK) == 3);
	CHECK(duel.can_activate(spells.back(), effect).has_value() == (response == judgment));
	if (response == judgment)
	{
		REQUIRE(duel.activate(spells.back(), effect).has_value());
		CHECK(zone_count(duel, player, domain::Zone::DECK) == 1);
	}
}

TEST_CASE("flow::Duel 连锁:1速效果不能响应")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, ignition_monster);
	config.decks[1] = make_deck(20, ignition_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手第1回合直接结束
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手召唤一只1速启动效果的怪兽
	advance_to(duel, domain::Phase::MAIN_1);

	const auto opponent_monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(opponent_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手召唤并发动1速启动效果
	advance_to(duel, domain::Phase::MAIN_1);

	const auto my_monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(my_monster, main_phase_column(), false).has_value());
	selector.chain_windows.clear();

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.activate(my_monster, effect).has_value());

	// 双方的窗口都没有候选:1速不能连锁 1速
	REQUIRE(selector.chain_windows.size() == 2);
	CHECK(selector.chain_windows[0].empty());
	CHECK(selector.chain_windows[1].empty());

	// 连锁只有这一环,正常结算(抽 1)
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
}

TEST_CASE("flow::Duel B2 诱发结算后确认次数并保留在快照中")
{
	constexpr domain::CardCode trigger{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trigger, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = {trigger, trigger};
	config.decks[1] = make_deck(2, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	REQUIRE(hand.size() == 1);
	REQUIRE(duel.normal_summon(hand.front(), main_phase_column(), false).has_value());
	CHECK(life_of(duel, config.first) == config.life_points + 100);
	const auto& uses = hand.front().get().effect_uses();
	REQUIRE(uses.size() == 2);
	for (const auto& use: uses)
	{
		CHECK(use.count == 1);
		CHECK(use.pending == 0);
	}
	const auto hash = duel.hash();
	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == hash);
}
