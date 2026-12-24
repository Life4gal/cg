#include "fixture.hpp"
#include "session_checks.hpp"

#include <cg/execution/summon/normal_summon_requirement.hpp>

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("execution::NormalSummonRequirement 只按本次手续支持的怪兽区和控制者匹配整组祭品")
{
	using Source = domain::SummonMaterialSource;
	using Side = domain::RelativePlayer;
	using Zone = domain::Zone;
	using Column = domain::FieldColumn;
	using Tribute = execution::NormalSummonTribute;
	constexpr execution::NormalSummonRequirement requirement{2, {Source::FIELD, Source::HAND, Source::GRAVEYARD}};
	constexpr Tribute own{Side::SELF, Zone::MONSTER, Column::C2};
	constexpr Tribute extra{Side::SELF, Zone::EXTRA_MONSTER, Column::EX1};
	CHECK(requirement.accepts(std::array{own, extra}));
	CHECK_FALSE(requirement.accepts(std::array{own, own}));
	CHECK_FALSE(requirement.accepts(std::array{own, Tribute{Side::OPPONENT, Zone::MONSTER, Column::C2}}));
	CHECK_FALSE(requirement.accepts(std::array{own, Tribute{Side::SELF, Zone::EXTRA_MONSTER, Column::C3}}));
	for (const auto zone: {Zone::HAND, Zone::GRAVEYARD})
	{
		CHECK_FALSE(requirement.accepts(std::array{own, Tribute{Side::SELF, zone, std::nullopt}}));
	}
}

TEST_CASE("flow::Duel 通常召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 7;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!first_hand.empty());
	const auto beast = first_hand.front();

	// 抽卡阶段不能通常召唤
	CHECK(duel.can_normal_summon(beast, main_phase_column()).error().reason == domain::RejectReason::WRONG_PHASE);
	CHECK_FALSE(duel.normal_summon(beast, main_phase_column(), false).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);

	advance_to(duel, domain::Phase::MAIN_1);

	REQUIRE(duel.can_normal_summon(beast, main_phase_column()).has_value());
	REQUIRE(duel.normal_summon(beast, main_phase_column(), false).has_value());

	CHECK(state::zone_of(beast.get()) == domain::Zone::MONSTER);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);

	const auto& record = beast.get().summon_record();
	CHECK(record.controller == domain::Player::FIRST);
	CHECK(record.method == domain::SummonMethod::NORMAL);
	CHECK(record.turn_id == duel.turn().turn_id());

	// 本回合第二次通常召唤被拒绝
	const auto second = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::FieldColumn other{domain::FieldColumn::C2};
	CHECK(duel.can_normal_summon(second, other).error().reason == domain::RejectReason::ALREADY_PERFORMED);
	CHECK_FALSE(duel.normal_summon(second, other, false).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
}

TEST_CASE("flow::Duel 非法召唤不留副作用")
{
	const Fixture fixture{};
	TestSelector selector{};

	// 手牌只有魔法
	flow::DuelConfig config{};
	config.decks[0] = {plain_spell};
	config.decks[1] = {plain_spell};
	config.hand_size = 1;
	config.seed = 3;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!first_hand.empty());
	const auto spell = first_hand.front();

	CHECK(duel.can_normal_summon(spell, main_phase_column()).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK_FALSE(duel.normal_summon(spell, main_phase_column(), false).has_value());
	CHECK(state::zone_of(spell.get()) == domain::Zone::HAND);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(!opponent_hand.empty());
	CHECK(duel.can_normal_summon(opponent_hand.front(), main_phase_column()).error().reason == domain::RejectReason::NOT_YOUR_TURN);
}

TEST_CASE("flow::Duel C1 上级召唤:祭品数量与解放")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[0].insert(config.decks[0].end(), 20, tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto split_hand = [&]() -> std::pair<std::vector<state::reference_slot_type>, std::vector<state::reference_slot_type>>
	{
		std::vector<state::reference_slot_type> lows{};
		std::vector<state::reference_slot_type> highs{};

		for (const auto card: hand_of(duel, domain::Player::FIRST))
		{
			if (card.get().code() == tribute_monster)
			{
				highs.push_back(card);
			}
			else
			{
				lows.push_back(card);
			}
		}

		return {lows, highs};
	};

	advance_to(duel, domain::Phase::MAIN_1);

	auto [lows, highs] = split_hand();
	REQUIRE(lows.size() >= 2);
	REQUIRE(highs.size() >= 1);

	const auto high = highs.front();
	const std::array<state::reference_slot_type, 2> tributes{lows[0], lows[1]};

	// 7星不能直接通常召唤
	CHECK(duel.can_normal_summon(high, main_phase_column()).error().reason == domain::RejectReason::INVALID_TARGET);

	// 祭品还在手牌:上级召唤被拒
	CHECK(duel.can_tribute_summon(high, main_phase_column(), tributes).error().reason == domain::RejectReason::INVALID_TARGET);

	// 第1回合:召唤第1只祭品
	constexpr domain::FieldColumn place_c1{domain::FieldColumn::C1};
	REQUIRE(duel.normal_summon(lows[0], place_c1, false).has_value());

	// 过一手回到自己回合,召唤第2只祭品(每回合只有一次召唤权)
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::FieldColumn place_c2{domain::FieldColumn::C2};
	REQUIRE(duel.normal_summon(lows[1], place_c2, false).has_value());

	// 再过一手:祭品已就位,召唤权也是新的
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 2);

	// 祭品数量与重复都要拦住
	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};

	const std::array<state::reference_slot_type, 1> one_tribute{lows[0]};
	const std::array<state::reference_slot_type, 2> duplicated{lows[0], lows[0]};

	CHECK(duel.can_tribute_summon(high, free_placement, one_tribute).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(duel.can_tribute_summon(high, free_placement, duplicated).error().reason == domain::RejectReason::INVALID_TARGET);
	REQUIRE(duel.can_tribute_summon(high, free_placement, std::span{tributes}).has_value());

	// 同一快照恢复出的另一局有相同格位和句柄,实例不能混用
	{
		TestSelector other_selector{};
		flow::Duel other{fixture.cards(), execution::DecisionDriver{other_selector.wait}, config};
		REQUIRE(other.restore(duel.snapshot()).has_value());
		const auto foreign = other.handles().resolve(duel.handles().handle_of(lows[0]).value()).value();
		CHECK_FALSE(duel.can_tribute_summon(high, place_c1, std::array{foreign, lows[1]}).has_value());
		CHECK_FALSE(other.can_tribute_summon(high, place_c1, field_of(other, domain::Player::FIRST)).has_value());
	}

	// 只提供两个祭品时,两种表示都能选择已腾空的列。
	client::Session client{1, config.first};
	REQUIRE(client.apply(active_update(duel, fixture.cards(), config)));
	const auto current = hand_of(duel, config.first);
	REQUIRE(std::ranges::any_of(client.normal_summon_candidates(), [&](const flow::CardLocation& location)
		{
		return current.at(location.index.value()) == high;
		}));
	for (const auto& location: client.normal_summon_candidates())
	{
		const auto card = current.at(location.index.value());
		if (card.get().code() != tribute_monster)
		{
			continue;
		}
		for (const auto type: {domain::NormalSummonType::SUMMON, domain::NormalSummonType::SET})
		{
			REQUIRE(client.begin_normal_summon(location, type));
			REQUIRE(client.normal_summon_draft()->candidates.size() == 2);
			for (const auto tribute: tributes)
			{
				const auto column = domain::column_of(tribute.get().placement());
				REQUIRE(client.toggle_tribute({config.first, domain::Zone::MONSTER, column, {}}));
			}
			REQUIRE(client.normal_summon_draft()->columns.size() == 5);
			for (const auto column: client.normal_summon_draft()->columns)
			{
				CHECK(duel.can_tribute_summon(card, column, tributes));
			}
			REQUIRE(client.cancel());
		}
	}

	// 上级召唤:祭品进墓地,怪兽上场
	const auto high_handle = duel.handles().handle_of(high);
	REQUIRE(high_handle.has_value());

	REQUIRE(duel.tribute_summon(high, free_placement, false, std::span{tributes}).has_value());

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	const auto summoned = duel.handles().resolve(*high_handle);
	REQUIRE(summoned.has_value());

	const auto& record = summoned->get().summon_record();
	CHECK(record.method == domain::SummonMethod::TRIBUTE);
	CHECK(record.materials.size() == 2);

	// 召唤权已用掉
	const auto remaining = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!remaining.empty());
	CHECK(duel.can_normal_summon(remaining.front(), main_phase_column()).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 召唤形式:原本等级与脚本例外")
{
	const Fixture fixture{};
	TestSelector selector{};

	// 7星但"自己场上没有怪兽时可不作解放召唤"
	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, no_tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() >= 2);

	// 空场:默认形式(2只祭品) + 脚本形式(0只祭品)
	{
		const auto modes = duel.normal_summon_requirements(hand.front());
		REQUIRE(modes.size() == 2);
		CHECK(std::ranges::contains(modes, 2, &execution::NormalSummonRequirement::tributes));
		CHECK(std::ranges::contains(modes, 0, &execution::NormalSummonRequirement::tributes));

		REQUIRE(duel.can_normal_summon(hand.front(), main_phase_column()).has_value());
	}

	// 召唤成功后场上有了怪兽,脚本形式失效,只剩"2只祭品"
	REQUIRE(duel.normal_summon(hand.front(), main_phase_column(), false).has_value());

	{
		const auto modes = duel.normal_summon_requirements(hand[1]);
		REQUIRE(modes.size() == 1);
		CHECK(modes.front().tributes == 2);
	}

	// 下一回合(召唤权刷新、场上仍有怪兽):脚本形式不成立,不能直接通常召唤
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);

	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	CHECK(duel.can_normal_summon(hand[1], free_placement).error().reason == domain::RejectReason::INVALID_TARGET);
}

TEST_CASE("flow::Duel 召唤形式:对方场上的祭品")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[0].insert(config.decks[0].end(), 20, external_tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto split_hand = [&](const domain::Player player, const domain::CardCode wanted) -> std::vector<state::reference_slot_type>
	{
		std::vector<state::reference_slot_type> result{};

		for (const auto card: hand_of(duel, player))
		{
			if (card.get().code() == wanted)
			{
				result.push_back(card);
			}
		}

		return result;
	};

	advance_to(duel, domain::Phase::MAIN_1);

	const auto own_lows = split_hand(domain::Player::FIRST, plain_monster);
	const auto own_highs = split_hand(domain::Player::FIRST, external_tribute_monster);
	REQUIRE(own_lows.size() >= 1);
	REQUIRE(own_highs.size() >= 1);

	// 自己回合1:召唤1只普通怪兽
	constexpr domain::FieldColumn place_c1{domain::FieldColumn::C1};
	REQUIRE(duel.normal_summon(own_lows.front(), place_c1, false).has_value());

	// 对手回合:也召唤1只
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(!opponent_hand.empty());
	REQUIRE(duel.normal_summon(opponent_hand.front(), place_c1, false).has_value());

	// 回到自己回合
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	const auto own_monster = field_of(duel, domain::Player::FIRST).front();
	const auto enemy_monster = field_of(duel, domain::Player::SECOND).front();
	const auto high = own_highs.front();

	// 自己场上的普通怪兽:只有"自己场上"这一种来源
	{
		const auto modes = duel.normal_summon_requirements(own_lows.front());
		REQUIRE(modes.size() == 1);
		CHECK_FALSE(modes.front().sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD));
	}

	// 声明了对方场景的卡:要求数量不变(仍按原本等级 2 只),但来源被拓宽
	{
		const auto modes = duel.normal_summon_requirements(high);
		REQUIRE(modes.size() == 1);
		CHECK(modes.front().tributes == 2);
		CHECK(modes.front().sources.contains(domain::SummonMaterialSource::FIELD));
		CHECK(modes.front().sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD));
	}

	// 自己1只 + 对方1只:只有声明了对方场景的形式能接受
	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	const std::array<state::reference_slot_type, 2> mixed{own_monster, enemy_monster};

	REQUIRE(duel.can_tribute_summon(high, free_placement, std::span{mixed}).has_value());

	// 只用对方的1只不够数量
	const std::array<state::reference_slot_type, 1> enemy_only{enemy_monster};
	CHECK(duel.can_tribute_summon(high, free_placement, std::span{enemy_only}).error().reason == domain::RejectReason::INVALID_TARGET);

	// 真的能召唤:自己的和对方的祭品都进墓地
	REQUIRE(duel.tribute_summon(high, free_placement, false, std::span{mixed}).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::MONSTER) == 0);
}

TEST_CASE("flow::Duel 效果授予一次通常召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {grant_summon_spell, plain_monster, plain_monster};
	config.decks[1] = {plain_monster, plain_monster, plain_monster};
	config.hand_size = 3;
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 手牌里找到那张魔法
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell_it = std::ranges::find_if(hand,
	                                           [](const state::reference_slot_type card) noexcept -> bool
	                                           {
		                                           return card.get().code() == grant_summon_spell;
	                                           });
	REQUIRE(spell_it != hand.end());

	const auto spell = *spell_it;

	// 发动 → 结算 → 授予一次召唤 → 测试选择器接受
	constexpr dsl::EffectRef effect{.code = grant_summon_spell, .index = 0};
	REQUIRE(duel.activate(spell, effect).has_value());

	// 怪兽上场,魔法进墓,召唤权没被消耗
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(state::zone_of(spell.get()) == domain::Zone::GRAVEYARD);

	const auto remaining = hand_of(duel, domain::Player::FIRST);
	REQUIRE(remaining.size() == 1);

	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	CHECK(duel.can_normal_summon(remaining.front(), free_placement).has_value());
}

TEST_CASE("flow::Duel C1 盖放怪兽不触发召唤成功时")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, trigger_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!hand.empty());

	const auto hand_before = hand.size();
	const auto set_card = hand.front();

	REQUIRE(duel.normal_summon(set_card, domain::FieldColumn::C1, true).has_value());

	// 里侧出场是"盖放":不触发这张卡的"召唤成功时抽1"
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before - 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);
	CHECK(state::zone_of(set_card.get()) == domain::Zone::MONSTER);
	CHECK(state::is_face_down(set_card.get()));
}

TEST_CASE("flow::Duel 变更表示形式")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	// 本回合召唤的怪兽不能变更表示形式
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 下个自己的回合:攻击 → 守备
	REQUIRE(duel.change_position(monster, domain::Position::FACE_UP_DEFENSE).has_value());
	CHECK(state::is_face_up_defense(monster.get()));

	// 同一回合只能变更一次
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_ATTACK).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	CHECK(choices<flow::action::ChangePosition>(active_update(duel, fixture.cards(), config)).empty());
}

TEST_CASE("flow::Duel 反转召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, domain::FieldColumn::C1, true).has_value());

	// 本回合盖放的不能反转召唤
	CHECK(duel.can_flip_summon(monster).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 反转召唤:里侧守备 → 表侧攻击(同时是"反转"与"反转召唤")
	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(state::is_face_up_attack(monster.get()));
	CHECK(monster.get().flipped());
	CHECK(monster.get().flip_summoned());
	CHECK(monster.get().properly_summoned());

	// 反转召唤的当回合不能再变更表示形式
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel C1 盖放与召唤之际的候选分离,神之宣告破坏召唤中的怪兽")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode jar{33508719};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, jar, plain_trap, trigger_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {judgment, plain_trap};
	config.decks[1] = make_deck(10, trigger_monster);
	auto setting = false;
	auto flip = false;
	SUBCASE("通常召唤被无效") {}
	SUBCASE("盖放只开放盖放后的快速效果窗口")
	{
		setting = true;
	}
	SUBCASE("反转召唤被无效,变形壶不发动")
	{
		flip = true;
		config.decks[0] = make_deck(10, jar);
		config.decks[1] = {judgment, plain_trap, judgment};
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	if (flip)
	{
		REQUIRE(duel.normal_summon(hand_of(duel, config.first).front(), main_phase_column(), true).has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}
	const auto defender = duel.turn().turn_player();
	const auto hand = hand_of(duel, defender);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto counter = std::ranges::find(hand, judgment, code);
	const auto trap = std::ranges::find(hand, plain_trap, code);
	REQUIRE(counter != hand.end());
	REQUIRE(trap != hand.end());
	REQUIRE(duel.set_spell_trap(*counter, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	REQUIRE(duel.set_spell_trap(*trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto player = duel.turn().turn_player();
	const auto monster = flip ? field_of(duel, player).front() : hand_of(duel, player).front();
	const auto deck = zone_count(duel, player, domain::Zone::DECK);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = setting ? 0 : 1;
	REQUIRE((flip ? duel.flip_summon(monster) : duel.normal_summon(monster, main_phase_column(), setting)).has_value());
	CHECK(zone_count(duel, player, domain::Zone::DECK) == deck);
	CHECK(duel.snapshot().normal_summoned == !flip);
	REQUIRE(!selector.chain_windows.empty());
	REQUIRE(selector.chain_windows.back().size() == 1);
	CHECK(selector.chain_windows.back().front().source == *trap);
	CHECK(selector.chain_lengths.back() == 0);
	if (setting)
	{
		CHECK(selector.chain_windows.size() == 1);
		CHECK(state::is_face_down(monster));
		CHECK(state::is_face_down(*counter));
		CHECK(life_of(duel, defender) == config.life_points);
		return;
	}

	// 自由时点的陷阱不能插入召唤之际,被无效后也只开一次响应窗口
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().source == *counter);
	CHECK(selector.chain_windows.front().front().effect.index == 0);
	CHECK(std::ranges::count(selector.chain_lengths, 0) == 2);
	CHECK(life_of(duel, defender) == 4000);
	CHECK(state::zone_of(monster) == domain::Zone::GRAVEYARD);
	CHECK_FALSE(monster.get().properly_summoned());
	const auto reason = monster.get().move_provenance().reason;
	CHECK(reason.contains(domain::Reason::DESTROY));
	CHECK(reason.contains(domain::Reason::EFFECT));
	CHECK_FALSE(reason.contains(domain::Reason::RULE));
}

TEST_CASE("flow::Duel C1 双方神之宣告:回合玩家先响应,第二环只能无效第一张的发动")
{
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {judgment, judgment, plain_monster};
	config.decks[1] = make_deck(3, judgment);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto own = hand.front().get().code() == judgment ? hand.front() : hand.back();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(own, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto other = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.set_spell_trap(other, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto current = hand_of(duel, config.first);
	const auto monster = current.front().get().code() == plain_monster ? current.front() : current.back();
	selector.chain_accepts = 2;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	REQUIRE(selector.chain_windows[0].size() == 1);
	CHECK(selector.chain_windows[0].front().source == own);
	CHECK(selector.chain_windows[0].front().effect.index == 0);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_windows[1].front().source == other);
	CHECK(selector.chain_windows[1].front().effect.index == 1);
	CHECK(own.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(other.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK(state::is_face_up_attack(monster));
	CHECK(monster.get().properly_summoned());
}

TEST_CASE("flow::Duel C1 只无效通常召唤时按规则送墓")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {summon_negate_trap, summon_negate_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 91;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手什么都不做,把回合交给后手
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手盖 1 张反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);

	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_negate_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手召唤:之际窗口里后手用陷阱无效它
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	selector.chain_accepts = 1;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	CHECK(selector.chain_accepts == 0);

	// 召唤被无效:怪兽直接送墓,不算登场;召唤权已消耗;陷阱送墓
	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(duel.can_normal_summon(monster, main_phase_column()).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	CHECK(monster.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK_FALSE(monster.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK_FALSE(monster.get().properly_summoned());
}

TEST_CASE("flow::Duel C1 反转召唤之际:对方可以无效反转召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满反击陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, flip_summon_negate_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 89;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:盖放一只怪兽(里侧守备)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	REQUIRE(state::is_face_down(monster.get()));

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖放"反转召唤之际无效"的反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == flip_summon_negate_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手反转召唤:之际窗口被无效 -> 怪兽送墓,不开"反转召唤成功"
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_accepts = 1;
	REQUIRE(duel.flip_summon(monster).has_value());

	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel C2 主要阶段退出提示只在本次退出请求的空链窗口有效")
{
	constexpr domain::CardCode trap{75025112}, rat{97017120};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trap, rat}).value();
	class HintSelector final : public TestSelector
	{
	public:
		std::vector<bool> hints;

		auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			if (!decision.candidates.empty())
			{
				hints.push_back(decision.has_hint);
			}
			return TestSelector::choose_chain(decision);
		}
	};
	HintSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(8, rat);
	config.decks[1] = make_deck(8, rat);
	flow::Duel duel{cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	auto setup = duel.snapshot();
	setup.turn_id = domain::TurnId{3};
	SUBCASE("主要阶段1")
	{
		setup.phase = domain::Phase::MAIN_1;
	}
	SUBCASE("主要阶段2")
	{
		setup.phase = domain::Phase::MAIN_2;
	}
	const auto& other = setup.state.player_boards[1].selection_order;
	for (const auto [index, column]: std::array{domain::FieldColumn::C1, domain::FieldColumn::C2} | std::views::enumerate)
	{
		auto& card = setup.state.cards.at(other[index]);
		card.code = trap;
		card.placement = domain::SpellTrapPlacement{column, domain::Position::FACE_DOWN_DEFENSE};
	}
	REQUIRE(duel.restore(setup).has_value());
	const auto monster = hand_of(duel, config.first).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	CHECK(selector.hints == std::vector<bool>{false});

	// 对方发动第一张。第二张可以连锁,也能在己方召唤成功后响应,两次均不继承退出提示
	selector.chain_accepts = 1;
	REQUIRE(duel.advance_phase(domain::Phase::END).has_value());
	CHECK(duel.turn().phase() == setup.phase);
	CHECK(selector.hints == std::vector<bool>{false, true, false, false});
	REQUIRE(duel.advance_phase(domain::Phase::END).has_value());
	CHECK(selector.hints == std::vector<bool>{false, true, false, false, true});
	CHECK(duel.turn().phase() == domain::Phase::END);
}

TEST_CASE("flow::Duel C2 追加召唤按产生请求的链环决定响应,成功诱发等到链后")
{
	// 模拟魍魉跋扈选手牌中无需解放的怪兽召唤或盖放,另一环为抽一张或黑洞
	constexpr domain::CardCode grant{70500059};
	constexpr domain::CardCode hole{53129443};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{grant, judgment, trigger_monster, plain_trap, hole, dragon});
	REQUIRE(cards.has_value());

	class SummonSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		std::size_t declarations{};
		bool triggered{};
		std::size_t activations{};
		bool setting{};
		std::size_t position_calls{};
		std::size_t location_calls{};
		std::size_t graveyard_at_location{};

		[[nodiscard]] auto select_monster_position(const execution::MonsterPositionDecision& decision) noexcept -> std::optional<domain::Position> override
		{
			++position_calls;
			// 追加通召先选表示,此时尚未解放或选区
			CHECK(location_calls == 0);
			return setting ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK;
		}

		[[nodiscard]] auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::AnyMonsterLocation> override
		{
			++location_calls;
			CHECK(decision.player == domain::Player::FIRST);
			CHECK(decision.candidates.size() == domain::total_field_columns);
			graveyard_at_location = zone_count(*duel, decision.player, domain::Zone::GRAVEYARD);
			return domain::MonsterLocation{.column = domain::FieldColumn::C5};
		}

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			if (duel == nullptr)
			{
				return std::nullopt;
			}
			const auto& chain = duel->chain();
			if (!chain.empty() && chain.front().effect_ref().code == trigger_monster)
			{
				// 召唤成功的必发抽卡另起一条链。原连锁两张陷阱已送墓
				triggered = true;
				CHECK(chain.size() == 1);
				CHECK(zone_count(*duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
			}
			if (decision.candidates.empty())
			{
				return std::nullopt;
			}
			if (decision.player == domain::Player::FIRST)
			{
				return 0;
			}

			// 放过两次魔陷卡的发动,只用神之宣告无效召唤
			CHECK(decision.candidates.size() == 1);
			if (decision.candidates.front().effect.index == 1)
			{
				++activations;
				CHECK(decision.length == activations);
				return std::nullopt;
			}
			++declarations;
			CHECK(decision.length == 0);
			CHECK(zone_count(*duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
			return invalid_chain_index ? decision.candidates.size() : 0;
		}
	};

	auto first = grant;
	auto second = plain_trap;
	SummonSelector selector{};
	SUBCASE("连锁 1 盖放只产生盖放事件,不开放召唤无效窗口")
	{
		selector.setting = true;
	}
	SUBCASE("连锁 2 盖放不登记召唤成功,第一环照常处理")
	{
		selector.setting = true;
		std::swap(first, second);
	}
	SUBCASE("连锁 1 召唤,即使有第二环也能无效") {}
	SUBCASE("连锁 1 召唤之际响应越界,仍处理召唤成功的必发效果")
	{
		selector.invalid_chain_index = true;
	}
	SUBCASE("连锁 2 召唤,第一环抽卡后再处理召唤成功诱发")
	{
		std::swap(first, second);
	}
	SUBCASE("连锁 2 召唤的怪兽可被第一环黑洞破坏,离场后不发动场上诱发")
	{
		first = hole;
		second = grant;
	}
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(8, trigger_monster);
	config.decks[1] = make_deck(5, judgment);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	// 预置两张盖卡,保证各分支的手牌、卡组和盖放回合一致
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto set_card = [&](const std::size_t index, const domain::CardCode code, const domain::FieldColumn column) -> void
	{
		auto& record = snapshot.state.cards.at(*duel.handles().handle_of(hand[index]));
		record.code = code;
		record.placement = domain::SpellTrapPlacement{.column = column, .position = domain::Position::FACE_DOWN_DEFENSE};
	};
	set_card(0, first, domain::FieldColumn::C1);
	set_card(1, second, domain::FieldColumn::C2);
	if (first == hole)
	{
		// 黑洞发动时对方场上已有怪兽,结算时连同新召唤的怪兽一起破坏
		const auto opponent = hand_of(duel, domain::Player::SECOND).front();
		auto& record = snapshot.state.cards.at(*duel.handles().handle_of(opponent));
		record.code = dragon;
		record.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	}
	const auto source = duel.handles().handle_of(hand.front());
	REQUIRE(source.has_value());
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto counter = hand_of(duel, domain::Player::SECOND).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(counter, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, config.first).front();
	const auto deck = zone_count(duel, config.first, domain::Zone::DECK);
	selector.duel = &duel;
	const auto spell_trap = duel.handles().resolve(*source);
	REQUIRE(spell_trap.has_value());
	const auto result = duel.activate(*spell_trap, {.code = first, .index = 0});
	REQUIRE(result.has_value() == !selector.invalid_chain_index);
	if (!result)
	{
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	}
	const auto declared = first == grant && !selector.setting;
	const auto negated = declared && !selector.invalid_chain_index;
	const auto remains = !negated && first != hole;
	CHECK_FALSE(duel.snapshot().normal_summoned);
	CHECK(selector.activations == 2);
	CHECK(selector.declarations == (declared ? 1 : 0));
	CHECK(life_of(duel, domain::Player::SECOND) == (negated ? 4000 : 8000));
	CHECK(state::is_face_down(counter) == !negated);
	// 授予召唤的测试陷阱在墓地响应盖放。两种连锁位置都必须保留且只产生一次盖放事件。
	CHECK(life_of(duel, config.first) == (selector.setting ? 8100 : 8000));
	CHECK(selector.triggered == (remains && !selector.setting));
	CHECK(state::zone_of(monster) == (remains ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
	CHECK(monster.get().properly_summoned() == (!negated && !selector.setting));
	CHECK(selector.position_calls == 1);
	CHECK(selector.location_calls == 1);
	// 连锁 1 等两张魔陷送墓后才选位,连锁 2 选位时两张魔陷都还在场上
	CHECK(selector.graveyard_at_location == (first == grant ? 2 : 0));
	if (remains)
	{
		const auto field = domain::field_info_of(monster.get().placement());
		REQUIRE(field.has_value());
		CHECK(field->column == domain::FieldColumn::C5);
		CHECK(state::is_face_down(monster) == selector.setting);
	}
	if (first == hole)
	{
		CHECK(monster.get().move_provenance().reason.contains(domain::Reason::DESTROY));
		CHECK(field_of(duel, domain::Player::SECOND).empty());
	}
	const auto drawn = first == hole ? 0uz : negated || selector.setting ? 1uz : 2uz;
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == deck - drawn);
}

TEST_CASE("flow::Duel C2 神之宣告只能响应死者苏生的发动,不能响应处理中的特殊召唤")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, reborn, dragon});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = {reborn, dragon};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr auto player = domain::Player::SECOND;
	auto snapshot = duel.snapshot();
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (card.code == dragon)
		{
			card.placement = domain::GraveyardPlacement{};
		}
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(duel.activate(hand_of(duel, player).front(), {.code = reborn, .index = 0}).has_value());
	REQUIRE(selector.chain_windows.size() == 2);
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().effect.code == judgment);
	CHECK(selector.chain_windows.front().front().effect.index == 1);
	CHECK(selector.chain_windows.back().empty());
	const auto field = field_of(duel, player);
	REQUIRE(field.size() == 1);
	CHECK(field.front().get().code() == dragon);
}

TEST_CASE("flow::Duel C2 效果授予的通召可以被无效")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 起手 5 张(共 6 张牌里取 5):一定有这张魔法,也有怪兽
	config.decks[0] = {grant_summon_spell, grant_summon_spell, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = make_deck(16, summon_negate_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 109;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖放"无效通常召唤"的反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_negate_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手:发动"授予一次通常召唤";召唤宣言之际被无效
	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == grant_summon_spell;
		}
	);
	REQUIRE(spell != first_hand.end());

	constexpr dsl::EffectRef effect{.code = grant_summon_spell, .index = 0};
	selector.chain_accepts = 1;
	REQUIRE(duel.activate(*spell, effect).has_value());

	// 怪兽被无效送墓:场上一只不剩,墓地是"魔法 + 被无效的怪兽"
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}
