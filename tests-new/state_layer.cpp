#include <map>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>

#include <doctest/doctest.h>

namespace
{
	using namespace cg;

	class IdentityPool
	{
	public:
		using identities_type = std::map<domain::CardCode, dsl::CardIdentity>;

	private:
		identities_type identities_;

	public:
		auto make(const domain::CardCode code, const domain::CardType type) noexcept -> state::Identity
		{
			if (const auto it = identities_.find(code);
				it != identities_.end())
			{
				return state::Identity{it->second};
			}

			const auto kind = [type] noexcept -> dsl::CardIdentity::Kind
			{
				switch (type)
				{
					case domain::CardType::MONSTER:
					{
						return dsl::CardIdentity::Monster{};
					}
					case domain::CardType::SPELL:
					{
						return dsl::CardIdentity::Spell{};
					}
					case domain::CardType::TRAP:
					{
						return dsl::CardIdentity::Trap{};
					}
					default: // NOLINT(clang-diagnostic-covered-switch-default)
					{
						std::unreachable();
					}
				}
			}();

			return state::Identity{identities_.emplace(code, dsl::CardIdentity{code, kind}).first->second};
		}
	};

	IdentityPool g_identity_pool;
}

TEST_CASE("state:: 卡组顺序与移动")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	const auto& identity = g_identity_pool.make(domain::CardCode{89631139}, domain::CardType::MONSTER);

	auto& a = world.create_card(domain::Player::FIRST, identity);
	auto& b = world.create_card(domain::Player::FIRST, identity);

	modify.move_to_deck_top(a, {domain::Reason::RULE});
	modify.move_to_deck_top(b, {domain::Reason::RULE});

	// 后放顶部的在顶部
	const auto& deck = query.test_player_board(domain::Player::FIRST).deck_zones;
	REQUIRE(deck.size() == 2);
	CHECK(deck.top() == b);
	CHECK(deck.select(0) == a);

	// 顶部 -> 手牌
	modify.move_to_hand(b, {domain::Reason::DRAW});
	CHECK(state::zone_of(b) == domain::Zone::HAND);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::DECK) == 1);
	CHECK(b.move_provenance().reason.contains(domain::Reason::DRAW));
}

TEST_CASE("state:: 场上放置/覆盖/取出")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	const auto& identity = g_identity_pool.make(domain::CardCode{53129443}, domain::CardType::MONSTER);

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

	const auto& identity = g_identity_pool.make(domain::CardCode{1861629}, domain::CardType::MONSTER);

	auto& first = world.create_card(domain::Player::FIRST, identity);
	auto& second = world.create_card(domain::Player::SECOND, identity);

	modify.place(first, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(second, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX2, .position = domain::Position::FACE_UP_ATTACK});

	CHECK(state::zone_of(first) == domain::Zone::EXTRA_MONSTER);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER) == 2);
	CHECK(query.count_zone_card_controlled(domain::Player::FIRST, domain::Zone::EXTRA_MONSTER) == 1);
	CHECK(query.count_zone_card_controlled(domain::Player::SECOND, domain::Zone::EXTRA_MONSTER) == 1);
}

TEST_CASE("state:: 未知卡 = 真实实例 + 空身份")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	auto& hidden = world.create_card(domain::Player::SECOND);
	modify.place(hidden, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE});

	CHECK(hidden.has_identity() == false);
	CHECK_FALSE(hidden.identity().known());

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

		const auto& identity = g_identity_pool.make(domain::CardCode{81439173}, domain::CardType::SPELL);

		// 自己手牌 1 张(实例已知)
		auto& mine = client.create_card(domain::Player::FIRST, identity);
		modify.place(mine, domain::HandPlacement{});

		modify.set_hidden_data(state::HiddenData{.opponent_deck = 35, .opponent_extra_deck = 3, .opponent_hand = 4, .opponent_banished = 2});

		CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::HAND) == 4);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::DECK) == 35);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::EXTRA_DECK) == 3);
		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::BANISHED) == 2);
		CHECK(query.is_zone_empty(domain::Player::SECOND, domain::Zone::HAND) == false);
	}

	{
		// 服务端(全知)忽略HiddenData
		state::State server{};
		state::Query query{server};
		state::Modify modify{server};

		modify.set_hidden_data(state::HiddenData{.opponent_deck = 35, .opponent_extra_deck = 3, .opponent_hand = 4, .opponent_banished = 2});

		CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::HAND) == 0);
	}
}

TEST_CASE("state:: 袋区归属拥有者,场上归属控制者")
{
	state::State world{};
	state::Query query{world};
	state::Modify modify{world};

	const auto& identity = g_identity_pool.make(domain::CardCode{89631139}, domain::CardType::MONSTER);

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

	const auto& identity = g_identity_pool.make(domain::CardCode{89631139}, domain::CardType::MONSTER);

	auto& card = world.create_card(domain::Player::FIRST, identity);

	CHECK(card.properly_summoned() == false);

	modify.set_summon_record(card, domain::Player::FIRST, domain::SummonMethod::NORMAL, domain::HandPlacement{}, {});
	CHECK(card.properly_summoned());

	modify.place(card, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(card.face_up_generation() == 0);

	modify.move_to_graveyard(card, utility::EnumMask<domain::Reason>{domain::Reason::EFFECT});
	CHECK(card.face_up_generation() == 1);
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

	const auto& identity = g_identity_pool.make(domain::CardCode{89631139}, domain::CardType::MONSTER);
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

TEST_CASE("state::Identity:未知身份不允许读取")
{
	const dsl::CardIdentity identity{domain::CardCode{1}, dsl::CardIdentity::Spell{}};
	const state::Identity known{identity};

	CHECK(known.known());
	REQUIRE(known.get() != nullptr);
	CHECK(known.get()->code == domain::CardCode{1});

	constexpr state::Identity unknown{};
	CHECK_FALSE(unknown.known());
	CHECK(unknown.get() == nullptr);
}
