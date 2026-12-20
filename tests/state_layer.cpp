#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>

#include <doctest/doctest.h>

using namespace cg;

TEST_CASE("state:: 卡组顺序与移动")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{89631139};

	auto& bottom = world.create_card(domain::Player::FIRST, identity);
	auto& middle = world.create_card(domain::Player::FIRST, identity);
	auto& top = world.create_card(domain::Player::FIRST, identity);

	CHECK(query.deck_top(domain::Player::FIRST) == nullptr);
	modify.move_to_deck_top(bottom, {domain::Reason::RULE});
	modify.move_to_deck_top(middle, {domain::Reason::RULE});
	modify.move_to_deck_top(top, {domain::Reason::RULE});

	// 后放顶部的在顶部
	const auto& deck = query.test_player_board(domain::Player::FIRST).deck_zones;
	REQUIRE(deck.size() == 3);
	CHECK(deck.top() == &top);
	CHECK(deck.select(0) == bottom);
	CHECK(query.deck_top(domain::Player::FIRST) == &top);

	// 顶部 -> 手牌
	modify.move_to_hand(top, {domain::Reason::DRAW});
	CHECK(state::zone_of(top) == domain::Zone::HAND);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 2);
	CHECK(query.deck_top(domain::Player::FIRST) == &middle);
	CHECK(top.move_provenance().reason.contains(domain::Reason::DRAW));
}

TEST_CASE("state:: 抽卡结果保留取牌顺序并区分抽完与不足")
{
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	constexpr auto player = domain::Player::SECOND;
	constexpr domain::CardCode identity{70100003};
	auto& bottom = world.create_card(player, identity);
	auto& top = world.create_card(player, identity);
	modify.move_to_deck_top(bottom, {domain::Reason::RULE});
	modify.move_to_deck_top(top, {domain::Reason::RULE});

	const auto zero = query.deck_peek(player, 0);
	CHECK(zero.cards.empty());
	CHECK_FALSE(zero.insufficient());
	CHECK(query.deck_top(player) == &top);

	const auto before = world.hash();
	const auto partial = query.deck_peek(player, 3);
	CHECK(partial.requested == 3);
	CHECK(partial.insufficient());
	REQUIRE(partial.cards.size() == 2);
	CHECK(partial.cards.front() == top);
	CHECK(partial.cards.back() == bottom);

	const auto peek = query.deck_peek(player, 2);
	REQUIRE_FALSE(peek.insufficient());
	CHECK(peek.requested == 2);
	CHECK(peek.cards == partial.cards);
	CHECK(world.hash() == before);
	CHECK(query.count_zone_card(player, domain::Zone::HAND) == 0);

	const auto drawn = modify.draw_cards(peek);
	CHECK(drawn == peek.cards);
	CHECK(query.count_zone_card(player, domain::Zone::HAND) == 2);
	CHECK(top.move_provenance().reason.contains(domain::Reason::DRAW));
	CHECK(bottom.move_provenance().reason.contains(domain::Reason::DRAW));
	const auto empty = query.deck_peek(player, 1);
	CHECK(empty.requested == 1);
	CHECK(empty.insufficient());
	CHECK(empty.cards.empty());
}

TEST_CASE("state:: 场上放置/覆盖/取出")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{53129443};

	auto& a = world.create_card(domain::Player::FIRST, identity);
	auto& b = world.create_card(domain::Player::FIRST, identity);

	modify.place(a, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(state::zone_of(a) == domain::Zone::MONSTER);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(query.count_zone_empty_card(domain::Player::FIRST, domain::Zone::MONSTER) == domain::total_field_columns - 1);

	// 同列覆盖
	modify.place(b, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE});
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(query.select_location_card(domain::Player::FIRST, domain::MonsterLocation{.column = domain::FieldColumn::C1}) == &b);

	// 表侧/里侧统计:位置在实例上,区域直接读
	const auto& monsters = query.test_player_board(domain::Player::FIRST).monster_zones;
	CHECK(monsters.face_up_count() == 0);
	CHECK(monsters.face_down_count() == 1);

	modify.move_to_graveyard(b, {domain::Reason::EFFECT});
	CHECK(state::zone_of(b) == domain::Zone::GRAVEYARD);
	CHECK(monsters.empty());
}

TEST_CASE("state:: 额外怪兽区共享,归属按控制者")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{1861629};

	auto& first = world.create_card(domain::Player::FIRST, identity);
	auto& second = world.create_card(domain::Player::SECOND, identity);

	modify.place(first, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(second, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX2, .position = domain::Position::FACE_UP_ATTACK});

	CHECK(state::zone_of(first) == domain::Zone::EXTRA_MONSTER);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER) == 2);
	CHECK(query.count_zone_card_controlled(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER) == 1);
	CHECK(query.count_zone_card_controlled(domain::Player::SECOND, domain::Zone::EXTRA_MONSTER) == 1);

	const state::CardRelation original{first};
	CHECK_FALSE(modify.change_position(first, domain::Position::FACE_DOWN_DEFENSE));
	CHECK(state::zone_of(first) == domain::Zone::EXTRA_MONSTER);
	CHECK(state::column_of(first) == domain::FieldColumn::EX1);
	CHECK(state::is_face_down(first));
	CHECK(modify.change_position(first, domain::Position::FACE_UP_DEFENSE));
	CHECK(state::zone_of(first) == domain::Zone::EXTRA_MONSTER);
	CHECK(state::is_face_up_defense(first));
	CHECK(original.related());
	CHECK(query.count_zone_card_controlled(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER) == 1);
}

TEST_CASE("state:: 未知卡 = 真实实例 + 空身份")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	auto& hidden = world.create_card(domain::Player::SECOND);
	modify.place(hidden, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE});

	CHECK(hidden.has_code() == false);

	// 仍然可以按位置寻址/被选中
	CHECK(state::zone_of(hidden) == domain::Zone::SPELL_TRAP);
	CHECK(query.select_location_card(domain::Player::SECOND, domain::SpellTrapLocation{.column = domain::FieldColumn::C2}) == &hidden);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::SPELL_TRAP) == 1);
}

TEST_CASE("state:: HiddenCount:对手私有区域只给张数")
{
	{
		// 客户端视角:自己是 FIRST
		state::State client{domain::Player::FIRST};
		state::Query query{client};
		state::Modify modify{client};

		constexpr domain::CardCode identity{81439173};

		// 自己手牌 1 张(实例已知)
		auto& mine = client.create_card(domain::Player::FIRST, identity);
		modify.place(mine, domain::HandPlacement{});

		modify.test_set_hidden_data(state::HiddenData{.opponent_deck = 35, .opponent_extra_deck = 3, .opponent_hand = 4, .opponent_banished = 2});

		CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::HAND) == 4);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::DECK) == 35);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::EXTRA_DECK) == 3);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::BANISHED) == 2);
		CHECK(query.is_zone_empty(domain::Player::SECOND, domain::Zone::HAND) == false);

		// 按控制者筛选共享区时,仍须计入对方只有张数的手牌
		auto& monster = client.create_card(domain::Player::FIRST, domain::CardCode{23995346});
		modify.place(monster, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX1, .position = domain::Position::FACE_UP_ATTACK});
		constexpr utility::EnumMask zones{domain::Zone::HAND, domain::Zone::EXTRA_MONSTER};
		CHECK(query.count_zone_card_controlled(domain::Player::SECOND, domain::Zone::HAND) == 4);
		CHECK(query.count_zones_card_controlled(domain::Player::SECOND, zones) == 4);
		CHECK(query.count_zones_card_controlled(domain::Player::FIRST, zones) == 2);
	}

	{
		// 服务端(全知)忽略HiddenData
		state::State server{};
		state::Query query{server};
		state::Modify modify{server};

		modify.test_set_hidden_data(state::HiddenData{.opponent_deck = 35, .opponent_extra_deck = 3, .opponent_hand = 4, .opponent_banished = 2});

		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::HAND) == 0);
	}
}

TEST_CASE("state:: 袋区归属拥有者,场上归属控制者")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{89631139};

	auto& card = world.create_card(domain::Player::FIRST, identity);

	// 控制者变成 SECOND 后送去墓地:仍进拥有者(FIRST)的墓地
	modify.place(card, domain::Player::SECOND, domain::GraveyardPlacement{});

	CHECK(state::zone_of(card) == domain::Zone::GRAVEYARD);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::GRAVEYARD) == 0);
}

TEST_CASE("state:: CardInstance:正规召唤与表侧周期由行为推导")
{
	state::State world{};
	// state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{89631139};

	auto& card = world.create_card(domain::Player::FIRST, identity);

	CHECK(card.properly_summoned() == false);

	modify.set_summon_record(card, {}, domain::Player::FIRST, domain::SummonMethod::NORMAL, domain::HandPlacement{}, {});
	CHECK(card.properly_summoned());

	modify.place(card, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	const state::CardRelation original{card};
	CHECK(original.related());

	modify.move_to_graveyard(card, {domain::Reason::EFFECT});
	CHECK_FALSE(original.related());
}

TEST_CASE("state::CardRelation B2 翻里侧结束表侧次数,离场切断怪兽关联")
{
	constexpr auto player = domain::Player::FIRST;
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	auto& card = world.create_card(player, domain::CardCode{89631139});
	constexpr domain::MonsterPlacement original{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	modify.place(card, original);
	const state::CardRelation relation{card};
	dsl::Effect effect{};
	effect.usage = dsl::UsageRestriction{.kind = {dsl::UsageKind::ONCE_PER_CARD}, .count = 1, .verb = dsl::RestrictionVerb::USE};
	modify.record_use(state::CardRelation{card}, player, effect);
	modify.place(card, domain::Player::SECOND, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_DEFENSE});
	CHECK(relation.related());
	CHECK_FALSE(query.can_use(card, effect));
	modify.place(card, player, original);
	modify.change_position(card, domain::Position::FACE_DOWN_DEFENSE);
	CHECK(relation.related());
	CHECK(card.effect_uses().empty());
	CHECK(query.can_use(card, effect));
	modify.change_position(card, domain::Position::FACE_UP_ATTACK);
	CHECK(relation.related());
	modify.record_use(state::CardRelation{card}, player, effect);
	CHECK_FALSE(query.can_use(card, effect));
	modify.move_to_graveyard(card, {domain::Reason::EFFECT});
	const state::CardRelation graveyard{card};
	CHECK(query.can_use(card, effect));
	modify.record_use(graveyard, player, effect);
	CHECK_FALSE(query.can_use(card, effect));
	modify.place(card, original);
	CHECK_FALSE(graveyard.related());
	CHECK_FALSE(relation.related());
	CHECK(relation.card() == card);
	CHECK(query.can_use(card, effect));
}

TEST_CASE("state::Modify B2 旧环撤回只影响仍有效的使用次数")
{
	constexpr auto player = domain::Player::FIRST;
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	auto& card = world.create_card(player, domain::CardCode{89631139});
	modify.place(card, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	dsl::Effect effect{};
	effect.usage = dsl::UsageRestriction{.kind = {dsl::UsageKind::ONCE_PER_CARD}, .count = 1, .verb = dsl::RestrictionVerb::ACTIVATE};
	auto combined = effect;
	combined.usage->kind.add_with(dsl::UsageKind::TURN_PER_NAME);
	const state::CardRelation source{card};
	SUBCASE("以自身为代价离场后仅记录卡名次数")
	{
		modify.move_to_graveyard(card, {domain::Reason::COST});
		modify.record_use(source, player, combined);
		REQUIRE(card.effect_uses().size() == 1);
		CHECK(card.effect_uses().front().kind == dsl::UsageKind::TURN_PER_NAME);
		CHECK_FALSE(query.can_use(card, combined));
		CHECK(query.can_use(card, effect));
		modify.finish_use(card, player, combined, true);
		CHECK(query.can_use(card, combined));
	}
	SUBCASE("支付后仍在原区域")
	{
		modify.record_use(source, player, combined);
		SUBCASE("同一周期撤回全部维度")
		{
			modify.finish_use(card, player, combined, true);
			CHECK(query.can_use(card, combined));
		}
		SUBCASE("翻面后新环已经确认,旧环仅撤回卡名次数")
		{
			modify.change_position(card, domain::Position::FACE_DOWN_DEFENSE);
			modify.change_position(card, domain::Position::FACE_UP_ATTACK);
			REQUIRE(query.can_use(card, effect));
			CHECK_FALSE(query.can_use(card, combined));
			modify.record_use(state::CardRelation{card}, player, effect);
			modify.finish_use(card, player, effect, false);
			modify.finish_use(card, player, combined, true);
			CHECK_FALSE(query.can_use(card, effect));
			combined.usage->kind.remove_with(dsl::UsageKind::ONCE_PER_CARD);
			CHECK(query.can_use(card, combined));
		}
	}
}

TEST_CASE("state:: LP 与回合")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	modify.set_life_points(domain::Player::FIRST, 8000);
	CHECK(query.life_points(domain::Player::FIRST) == 8000);

	modify.change_life_points(domain::Player::FIRST, -1500);
	CHECK(query.life_points(domain::Player::FIRST) == 6500);

	modify.set_turn_id(domain::TurnId{7});
	CHECK(query.turn_id() == domain::TurnId{7});
}

TEST_CASE("state:: 场上移动保持控制者")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	constexpr domain::CardCode identity{89631139};

	auto& card = world.create_card(domain::Player::FIRST, identity);

	// 控制权给 SECOND,放到 SECOND 的魔陷区
	modify.place(card, domain::Player::SECOND, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(card.controller() == domain::Player::SECOND);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::SPELL_TRAP) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);

	// 场上再移动:仍留在控制者(SECOND)的场地
	modify.move_to_monster(card, {domain::Reason::RULE}, domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(card.controller() == domain::Player::SECOND);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::MONSTER) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::MONSTER) == 0);
}

TEST_CASE("state:: 使用次数:回合维度随回合清空,一次性维度保留")
{
	state::State world{};
	state::Modify modify{world};
	state::Query query{world};

	constexpr domain::CardCode identity{89631139};

	auto& card = world.create_card(domain::Player::FIRST, identity);
	modify.move_to_hand(card, {domain::Reason::RULE});

	const auto make_effect = [](const dsl::UsageKind kind) -> dsl::Effect
	{
		dsl::Effect effect{};
		effect.index = 0;
		effect.usage = dsl::UsageRestriction{.kind = utility::EnumMask<dsl::UsageKind>{kind}, .count = 1, .verb = dsl::RestrictionVerb::USE};

		return effect;
	};

	const auto turn = make_effect(dsl::UsageKind::TURN_PER_CARD);
	const auto name = make_effect(dsl::UsageKind::TURN_PER_NAME);
	const auto duel_once = make_effect(dsl::UsageKind::ONCE_PER_DUEL);

	CHECK(query.can_use(card, turn));
	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, turn);
	CHECK_FALSE(query.can_use(card, turn));

	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, name);
	CHECK_FALSE(query.can_use(card, name));

	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, duel_once);
	CHECK_FALSE(query.can_use(card, duel_once));

	// 回合切换:只清 TURN_*
	modify.clear_turn_flags();
	CHECK(query.can_use(card, turn));
	CHECK(query.can_use(card, name));
	CHECK_FALSE(query.can_use(card, duel_once));

	// 撤回(发动被无效)
	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, name);
	modify.finish_use(card, domain::Player::FIRST, name, true);
	CHECK(query.can_use(card, name));

	// 卡名维度按"使用时的玩家"记:控制权转移后对方可以用,原控制者仍然不行
	{
		auto& first_copy = world.create_card(domain::Player::FIRST, identity);
		auto& second_copy = world.create_card(domain::Player::FIRST, identity);
		modify.move_to_hand(first_copy, {domain::Reason::RULE});
		modify.move_to_hand(second_copy, {domain::Reason::RULE});

		modify.record_use(state::CardRelation{first_copy}, domain::Player::FIRST, name);
		CHECK_FALSE(query.can_use(second_copy, name));

		// 控制权交给 SECOND:同名限制按玩家算,对方可以用
		modify.place(second_copy, domain::Player::SECOND, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		CHECK(query.can_use(second_copy, name));

		// 原控制者仍然不能用
		auto& third_copy = world.create_card(domain::Player::FIRST, identity);
		modify.move_to_hand(third_copy, {domain::Reason::RULE});
		CHECK_FALSE(query.can_use(third_copy, name));
	}

	// 一个效果可以同时声明多个维度:回合维度清了,一次性维度还在
	{
		auto both = make_effect(dsl::UsageKind::TURN_PER_CARD);
		both.usage->kind.add_with(dsl::UsageKind::ONCE_PER_CARD);

		modify.record_use(state::CardRelation{card}, domain::Player::FIRST, both);
		CHECK_FALSE(query.can_use(card, both));

		modify.clear_turn_flags();
		CHECK_FALSE(query.can_use(card, both));
	}

	// 记录进入 State 指纹
	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, turn);
	const auto before = world.hash();
	modify.record_use(state::CardRelation{card}, domain::Player::FIRST, turn);
	CHECK(world.hash() != before);
}
