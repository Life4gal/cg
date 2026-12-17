#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel 召唤成功时点触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, trigger_monster);
	config.decks[1] = make_deck(40, trigger_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto summoned = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

	// 召唤成功 → 触发 → 结算 → 抽 1
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 34);
}

TEST_CASE("flow::Duel 结算产生的事件开启下一轮时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, self_loop_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 第一轮:效果破坏自身 -> 送墓触发特招回场(产生新事件)
	// 第二轮:特招成功触发 -> 回复1000
	constexpr dsl::EffectRef effect{.code = self_loop_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	CHECK(life_of(duel, domain::Player::FIRST) == 9000);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
}

TEST_CASE("flow::Duel D4 变形壶在伤害计算前翻面,计算后发动")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode legend{79814787};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode rush{70046172};
	constexpr domain::CardCode watcher{70500065};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, dragon, legend, stone, rush, watcher});
	REQUIRE(cards.has_value());

	class JarSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		const state::CardInstance* defender{};
		std::vector<bool> face_up{};
		std::vector<int> attacker_lp{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			if (decision.length == 0 && defender != nullptr)
			{
				// 突进依次可在攻击宣言、伤害步骤开始、伤害计算前发动
				CHECK(decision.candidates.front().effect.code == domain::CardCode{70046172});
				face_up.push_back(state::is_face_up_defense(*defender));
			}
			return TestSelector::choose_chain(decision);
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			for (const auto& choice: decision.candidates)
			{
				if (choice.window.source == dsl::TriggerSource{domain::EventCode::FLIP})
				{
					CHECK_FALSE(decision.optional);
					CHECK(choice.window.payload.sole_card() == defender);
					CHECK(&choice.source.card.get() == defender);
					CHECK(state::is_face_up_defense(*defender));
					attacker_lp.push_back(life_of(*duel, domain::Player::SECOND));
				}
			}
			return TestSelector::choose_triggers(decision);
		}
	};

	JarSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(8, dragon);
	config.decks[1] = make_deck(8, dragon);
	auto attack = dragon;
	auto target = jar;
	bool another = false;
	bool observe = false;
	SUBCASE("战破确定后仍在场上发动,结算后才送墓") {}
	SUBCASE("未战破时先扣除攻击方的战斗伤害")
	{
		attack = legend;
	}
	SUBCASE("战斗伤害决胜时不发动")
	{
		attack = legend;
		config.life_points = 300;
	}
	SUBCASE("另一张表侧变形壶不发动")
	{
		another = true;
		SUBCASE("被攻击的是变形壶") {}
		SUBCASE("被攻击的是其他怪兽")
		{
			target = stone;
		}
	}
	SUBCASE("抽卡不足决胜时不继续送墓")
	{
		config.decks[0].resize(6);
	}
	SUBCASE("战斗伤害、伤害计算后和反转诱发在同一条链")
	{
		attack = legend;
		observe = true;
	}

	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);
	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, first);
	const auto other = hand_of(duel, second);
	const auto defender = *duel.handles().handle_of(own.front());
	const auto attacker = *duel.handles().handle_of(other.front());
	auto& defending = snapshot.state.cards.at(defender);
	defending.code = target;
	defending.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	auto& attacking = snapshot.state.cards.at(attacker);
	attacking.code = attack;
	attacking.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(*duel.handles().handle_of(other.back())).code = rush;
	if (another || observe)
	{
		auto& extra = snapshot.state.cards.at(*duel.handles().handle_of(own.back()));
		extra.code = another ? jar : watcher;
		extra.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(defender);
	selector.defender = &monster.get();
	REQUIRE(duel.declare_attack(*duel.handles().resolve(attacker), monster).has_value());
	CHECK(selector.face_up == std::vector<bool>{false, false, true});
	if (config.life_points == 300)
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		CHECK(duel.outcome()->winner == first);
		CHECK(selector.attacker_lp.empty());
		CHECK(hand_of(duel, second).size() == 2);
		return;
	}
	if (target != jar)
	{
		CHECK(selector.attacker_lp.empty());
		CHECK(hand_of(duel, second).size() == 2);
		CHECK(state::zone_of(monster) == domain::Zone::GRAVEYARD);
		return;
	}
	CHECK(selector.attacker_lp == std::vector<int>{attack == legend ? 7700 : 8000});
	CHECK(hand_of(duel, second).size() == 5);
	if (observe)
	{
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 0, 0, 3, 3});
	}
	if (config.decks[0].size() == 6)
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
		CHECK(duel.outcome()->winner == second);
		CHECK(hand_of(duel, first).size() == 4);
		CHECK(state::is_face_up_defense(monster));
		return;
	}
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(hand_of(duel, first).size() == 5);
	CHECK(state::zone_of(monster) == (attack == legend ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
}

TEST_CASE("flow::Duel D4 效果翻面和反转召唤都只发动本次反转的变形壶")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode flip_spell{70500066};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, flip_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(8, jar);
	config.decks[1] = make_deck(8, jar);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto target = *duel.handles().handle_of(hand[0]);
	const auto other = *duel.handles().handle_of(hand[1]);
	const auto spell = *duel.handles().handle_of(hand[2]);
	snapshot.state.cards.at(target).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	snapshot.state.cards.at(other).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(spell).code = flip_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(target);
	SUBCASE("魔法结算后另开一条连锁,不算反转召唤")
	{
		REQUIRE(duel.activate(*duel.handles().resolve(spell), {.code = flip_spell, .index = 0}).has_value());
		CHECK_FALSE(monster.get().flip_summoned());
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1, 1, 1});
	}
	SUBCASE("反转召唤成功后发动一次")
	{
		REQUIRE(duel.flip_summon(monster).has_value());
		CHECK(monster.get().flip_summoned());
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1});
	}
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(monster.get().flipped());
	CHECK(state::is_face_up_attack(monster));
	CHECK_FALSE(duel.handles().resolve(other)->get().flipped());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 5);
}

TEST_CASE("flow::Duel 变形壶必发并同时检查双方抽卡不足")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode watcher{70500041};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, watcher});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	std::optional<domain::Player> winner{};
	SUBCASE("先手抽四张，后手抽五张")
	{
		config.decks[0] = make_deck(10, jar);
		config.decks[1] = make_deck(11, watcher);
		winner = domain::Player::SECOND;
	}
	SUBCASE("先手抽五张，后手无牌")
	{
		config.decks[0] = make_deck(11, jar);
		config.decks[1] = make_deck(6, watcher);
		winner = domain::Player::FIRST;
	}
	SUBCASE("先手无牌，后手抽四张，双方均不足")
	{
		config.decks[0] = make_deck(6, jar);
		config.decks[1] = make_deck(10, watcher);
	}
	SUBCASE("双方各抽五张，恰好抽完")
	{
		config.decks[0] = make_deck(11, jar);
		config.decks[1] = make_deck(11, watcher);
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::SECOND).front(), main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE_FALSE(duel.outcome().has_value());
	// 反转前双方都已通常抽过一张,后手的监听怪兽只见过先手的那次抽卡,已回复100 LP
	REQUIRE(life_of(duel, domain::Player::SECOND) == 8100);
	const auto first = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);
	const auto second = zone_count(duel, domain::Player::SECOND, domain::Zone::DECK);
	REQUIRE(first == config.decks[0].size() - 6);
	REQUIRE(second == config.decks[1].size() - 6);
	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 0);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == first);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == second);
	if (first == 5 && second == 5)
	{
		CHECK_FALSE(duel.outcome().has_value());
		return;
	}
	// 决胜组即使实际抽到了卡,也不再开启抽卡诱发窗口
	CHECK(life_of(duel, domain::Player::SECOND) == 8100);
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
	CHECK(duel.outcome()->winner == winner);
}

TEST_CASE("flow::Duel SEGOC 逐组询问双方,只将选中的效果入链")
{
	constexpr domain::CardCode mandatory{70500041};
	constexpr domain::CardCode optional{70500060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, quick_spell, mandatory, optional});
	REQUIRE(cards.has_value());

	class TriggerSelector final : public TestSelector
	{
	public:
		std::vector<std::pair<domain::Player, bool>> groups;
		bool duplicate{};

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			groups.emplace_back(decision.player, decision.optional);
			CHECK(decision.candidates.size() == (decision.optional ? 2 : 1));
			for (const auto& choice: decision.candidates)
			{
				CHECK(choice.controller == decision.player);
				CHECK(choice.optional == decision.optional);
			}
			if (!decision.optional)
			{
				return {0};
			}

			// 第一位玩家放弃,第二位玩家只选按实抽数回复的效果
			if (decision.player == domain::Player::FIRST)
			{
				return {};
			}
			return duplicate ? std::vector<std::size_t>{1, 1} : std::vector<std::size_t>{1};
		}
	};

	TriggerSelector selector{};
	SUBCASE("放弃和部分选择") {}
	SUBCASE("最后一组重复选择,此前各组也不入链")
	{
		selector.duplicate = true;
	}

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		const auto hand = hand_of(duel, player);
		REQUIRE(hand.size() >= 3);
		auto& forced = snapshot.state.cards.at(*duel.handles().handle_of(hand[0]));
		forced.code = mandatory;
		forced.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
		auto& choice = snapshot.state.cards.at(*duel.handles().handle_of(hand[1]));
		choice.code = optional;
		choice.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	const auto source = duel.handles().handle_of(hand_of(duel, config.first)[2]);
	REQUIRE(source.has_value());
	snapshot.state.cards.at(*source).code = quick_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto spell = duel.handles().resolve(*source);
	REQUIRE(spell.has_value());
	const auto activated = duel.activate(*spell, {.code = quick_spell, .index = 0});

	const auto opponent = domain::opponent_of(config.first);
	CHECK(selector.groups == decltype(selector.groups){{config.first, false}, {opponent, false}, {config.first, true}, {opponent, true}});
	if (selector.duplicate)
	{
		REQUIRE_FALSE(activated.has_value());
		CHECK(activated.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
		CHECK(life_of(duel, config.first) == config.life_points);
		CHECK(life_of(duel, opponent) == config.life_points);
		return;
	}
	REQUIRE(activated.has_value());
	// 两张必发各为控制者回复100、为抽卡玩家回复11,选发只为第二位玩家回复1
	CHECK(life_of(duel, config.first) == config.life_points + 122);
	CHECK(life_of(duel, opponent) == config.life_points + 101);
}

TEST_CASE("flow::Duel C4 抽卡批次、选发时点与链后响应")
{
	constexpr domain::CardCode pot{55144522};
	constexpr domain::CardCode mandatory{70500041};
	constexpr domain::CardCode optional{70500060};
	constexpr domain::CardCode response{70500051};
	constexpr domain::CardCode negate{70500061};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, quick_spell, damage_spell, pot, mandatory, optional, response, negate});
	REQUIRE(cards.has_value());

	class DrawSelector final : public TestSelector
	{
	public:
		bool negate_effect{};
		bool offered{};
		execution::EventWindowList forced{};
		execution::EventWindowList when{};
		execution::EventWindowList whenever{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			for (const auto& [index, choice]: decision.candidates | std::views::enumerate)
			{
				// 只响应最初的发动。链后记录是否能响应抽一张,不发动盖卡
				if (choice.effect.code == domain::CardCode{70500051} && choice.effect.index == 3)
				{
					offered = true;
				}
				if (choice.effect.code == quick_spell || (choice.effect.code == domain::CardCode{70500061} && choice.effect.index == (negate_effect ? 1 : 0)))
				{
					return static_cast<std::size_t>(index);
				}
			}
			return std::nullopt;
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			for (const auto& choice: decision.candidates)
			{
				auto& events = !decision.optional ? forced : choice.source.index == 0 ? when : whenever;
				events.push_back(choice.window);
			}
			// 倒序入链。限一次的选发「场合」应使用玩家先选的那一批
			auto order = TestSelector::choose_triggers(decision);
			std::ranges::reverse(order);
			return order;
		}
	};

	DrawSelector selector{};
	auto first = quick_spell;
	std::optional<domain::CardCode> second{};
	SUBCASE("单独抽一张") {}
	SUBCASE("一次抽二是一批")
	{
		first = pot;
	}
	SUBCASE("抽一后处理伤害,错过抽卡时点")
	{
		first = damage_spell;
		second = quick_spell;
	}
	SUBCASE("同链先抽一再抽二,只有抽二仍可选发时")
	{
		first = pot;
		second = quick_spell;
	}
	SUBCASE("无效第一环的发动再抽一,保留抽卡时点")
	{
		first = damage_spell;
		second = negate;
	}
	SUBCASE("仅无效第一环效果再抽一,第一环仍经过处理")
	{
		first = pot;
		second = negate;
		selector.negate_effect = true;
	}

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	// 直接预置局面,避免通常抽卡提前消耗观察怪兽的次数
	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, config.first);
	const auto other = hand_of(duel, domain::Player::SECOND);
	const auto source = duel.handles().handle_of(own.front());
	REQUIRE(source.has_value());
	snapshot.state.cards.at(*source).code = first;
	const auto place = [&](const auto card, const domain::CardCode code, const domain::Placement& placement) -> void
	{
		auto& entry = snapshot.state.cards.at(*duel.handles().handle_of(card));
		entry.code = code;
		entry.placement = placement;
	};
	place(other[0], mandatory, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	place(other[1], optional, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	place(other[2], response, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE});
	if (second)
	{
		place(*second == negate ? other[3] : own[1], *second, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE});
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto top = state::Query{duel.state()}.deck_peek(config.first, 3);
	const auto spell = duel.handles().resolve(*source);
	REQUIRE(spell.has_value());
	REQUIRE(duel.activate(*spell, {.code = first, .index = 0}).has_value());

	const auto double_draw = first == pot && second != negate;
	const auto two_batches = double_draw && second == quick_spell;
	const auto damage = first == damage_spell && second == quick_spell;
	const auto missed = damage || selector.negate_effect;
	CHECK(selector.offered == (!missed && !double_draw));
	REQUIRE(selector.forced.size() == (two_batches ? 2 : 1));
	REQUIRE(selector.whenever.size() == selector.forced.size());
	REQUIRE(selector.when.size() == (missed ? 0 : 1));
	if (!missed)
	{
		CHECK(selector.when.front().payload.amount == (double_draw ? 2 : 1));
	}
	std::size_t offset{};
	for (const auto& [index, window]: selector.forced | std::views::enumerate)
	{
		const auto count = double_draw && (!two_batches || index == 1) ? 2uz : 1uz;
		CHECK(window.chain_link == (second && index == 0 ? 2 : 1));
		CHECK(window.current == (!missed && (!two_batches || index == 1)));
		CHECK(window.payload.player == config.first);
		CHECK(window.payload.amount == count);
		CHECK(std::ranges::equal(window.payload.cards, std::span{top.cards}.subspan(offset, count)));
		CHECK(selector.whenever[index].payload.cards == window.payload.cards);
		offset += count;
	}
	CHECK(life_of(duel, config.first) == 8000 + 11 * offset);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000 - (damage ? 1000 : 0) + (two_batches ? 200 : 100) + (missed ? 0 : 1000) + (double_draw ? 2 : 1));
}

TEST_CASE("flow::Duel 通常抽卡和效果抽卡按次触发并保留抽卡玩家与张数")
{
	constexpr domain::CardCode watcher{70500041};
	constexpr domain::CardCode draw_two{55144522};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{watcher, draw_two, plain_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, watcher);

	SUBCASE("一次抽两张")
	{
		config.decks[1] = make_deck(10, draw_two);
	}
	SUBCASE("分两次各抽一张")
	{
		config.decks[1] = make_deck(10, plain_spell);
	}

	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::FIRST).front(), main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8100);
	CHECK(life_of(duel, domain::Player::SECOND) == 8011);

	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const dsl::EffectRef effect{.code = config.decks[1].front(), .index = 0};
	REQUIRE(duel.activate(hand.front(), effect).has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8200);
	if (effect.code == plain_spell)
	{
		CHECK(life_of(duel, domain::Player::SECOND) == 8022);
		REQUIRE(duel.activate(hand.back(), effect).has_value());
		CHECK(life_of(duel, domain::Player::FIRST) == 8300);
	}
	CHECK(life_of(duel, domain::Player::SECOND) == 8033);
}

TEST_CASE("flow::Duel 受到效果伤害时触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, damage_spell);
	config.decks[1] = make_deck(20, damage_watcher);
	config.seed = 79;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 后手先把"受到效果伤害时"的怪兽摆上场
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto watcher = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(watcher, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手发动效果伤害
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_spell;
		}
	);
	REQUIRE(spell != hand.end());

	constexpr dsl::EffectRef effect{.code = damage_spell, .index = 0};
	REQUIRE(duel.activate(*spell, effect).has_value());

	// 1000 效果伤害 → 触发抽 1
	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 13);
}

TEST_CASE("flow::Duel 有卡被除外时触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 起手 5 张里必定同时有怪兽和这张魔法(3 + 3 张里取 5)
	config.decks[0] = {plain_monster, plain_monster, plain_monster, banish_spell, banish_spell, banish_spell};
	config.decks[1] = make_deck(20, banish_watcher);
	config.hand_size = 5;
	config.seed = 83;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(monster != first_hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手摆上"有卡被除外时"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto watcher = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(watcher, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手除外自己场上的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == banish_spell;
		}
	);
	REQUIRE(spell != hand.end());

	const auto hand_before = zone_count(duel, domain::Player::SECOND, domain::Zone::HAND);
	constexpr dsl::EffectRef effect{.code = banish_spell, .index = 0};
	REQUIRE(duel.activate(*spell, effect).has_value());

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::BANISHED) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == hand_before + 1);
}
