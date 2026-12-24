#include <array>
#include <vector>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/event.hpp>
#include <cg/execution/movement.hpp>

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using enum domain::EventCode;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Reason = domain::Reason;
	using Zone = domain::Zone;

	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode nova{58069384}, cyber{70095154};

	struct Field
	{
		state::State world{};
		state::Modify modify{world};
		state::CardInstance& host = world.create_card(first, nova);
		state::CardInstance& a = world.create_card(first, cyber);
		state::CardInstance& b = world.create_card(second, cyber);

		Field()
		{
			modify.place(host, first, domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK});
			modify.place(a, first, domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK});
			modify.place(b, first, domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK});
		}
	};
}

TEST_CASE("state::Modify 三种移动入口均拒绝单独移动附属卡,清算后可再次移动")
{
	Field field{};
	auto& modify = field.modify;
	REQUIRE(modify.attach_overlays(field.host, {field.a}));
	CHECK_FALSE(modify.move_to_hand(field.a, {Reason::EFFECT}));
	CHECK_FALSE(modify.move_to_deck_top(field.a, {Reason::EFFECT}));
	CHECK_FALSE(modify.move_to_graveyard(field.a, {Reason::EFFECT}));
	CHECK(state::zone_of(field.a) == Zone::OVERLAY);
	CHECK(field.a.move_provenance().reason == utility::EnumMask{Reason::XYZ});
	REQUIRE(field.host.overlays().size() == 1);
	CHECK(field.host.overlays().front() == field.a);

	REQUIRE(modify.move_to_graveyard(field.host, {Reason::EFFECT}));
	CHECK(field.host.overlays().empty());
	const auto graveyard = state::Query{field.world}.collect_zone_card(first, Zone::GRAVEYARD);
	REQUIRE(graveyard.size() == 2);
	CHECK(graveyard[0] == field.host);
	CHECK(graveyard[1] == field.a);
	REQUIRE(modify.move_to_hand(field.a, {Reason::EFFECT}));
	CHECK(state::zone_of(field.a) == Zone::HAND);
}

TEST_CASE("execution::Movement 回卡组后同区重排仍成功,先前的素材只清算一次")
{
	Field field{};
	REQUIRE(field.modify.attach_overlays(field.host, {field.b}));
	REQUIRE(field.modify.move_to_deck(field.a, {Reason::RULE}));
	execution::PendingEventList events{};
	execution::Movement movement{field.world, events};
	const state::Query query{field.world};
	REQUIRE(movement.return_to_deck(field.host, Reason::EFFECT, domain::ReturnDeckPlacement::BOTTOM));
	CHECK(query.deck_top(first) == &field.a);
	REQUIRE(movement.return_to_deck(field.host, Reason::EFFECT, domain::ReturnDeckPlacement::TOP));
	CHECK(query.deck_top(first) == &field.host);
	REQUIRE(events.size() == 3);
	CHECK(events[0].code == RETURNED_TO_DECK);
	CHECK(events[0].payload.sole_card() == &field.host);
	CHECK(events[1].code == SENT_TO_GRAVEYARD);
	CHECK(events[1].payload.sole_card() == &field.b);
	CHECK(events[2].code == RETURNED_TO_DECK);
	CHECK(events[2].payload.sole_card() == &field.host);
}

TEST_CASE("execution::Movement 主卡事件在前,素材按附着顺序各规则送墓一次")
{
	Field field{};
	REQUIRE(field.modify.attach_overlays(field.host, {field.b, field.a}));
	execution::PendingEventList events{};
	execution::Movement movement{field.world, events};

	// 失效的普通区域引用既不移动附属卡,也不能产生虚假的事件或触发洗牌
	movement.discard(field.a, Reason::COST);
	CHECK_FALSE(movement.return_to_deck(field.b, Reason::EFFECT, domain::ReturnDeckPlacement::TOP));
	CHECK(events.empty());
	CHECK(state::zone_of(field.a) == Zone::OVERLAY);
	CHECK(state::zone_of(field.b) == Zone::OVERLAY);

	std::vector<domain::EventCode> expected;
	SUBCASE("效果破坏")
	{
		movement.destroy(field.host, {Reason::EFFECT, Reason::DESTROY});
		expected = {DESTROYED, EFFECT_DESTROYED, SENT_TO_GRAVEYARD};
	}
	SUBCASE("作为代价解放")
	{
		movement.release(field.host, {Reason::COST});
		expected = {RELEASED, SENT_TO_GRAVEYARD};
		CHECK(field.host.move_provenance().reason.contains(Reason::COST));
		CHECK(field.host.move_provenance().reason.contains(Reason::RELEASE));
	}
	SUBCASE("回额外卡组")
	{
		movement.return_to_extra_deck(field.host, Reason::EFFECT);
		expected = {SENT_TO_EXTRA_DECK};
	}
	SUBCASE("里侧除外")
	{
		movement.banish(field.host, Reason::EFFECT, Position::FACE_DOWN_DEFENSE);
		expected = {BANISHED};
		CHECK(domain::position_of(field.host.placement()) == Position::FACE_DOWN_DEFENSE);
	}

	REQUIRE(events.size() == expected.size() + 2);
	events.group_from(0);
	for (std::size_t index = 0; index < expected.size(); ++index)
	{
		CHECK(events[index].code == expected[index]);
		CHECK(events[index].payload.sole_card() == &field.host);
		CHECK(events[index].same_batch == (index != 0));
	}
	auto index = expected.size();
	for (const auto* material: {&field.b, &field.a})
	{
		const auto& event = events[index++];
		CHECK(event.code == SENT_TO_GRAVEYARD);
		CHECK(event.payload.sole_card() == material);
		CHECK(event.same_batch);
		CHECK(material->controller() == material->owner());
		CHECK(material->move_provenance().reason == utility::EnumMask{Reason::RULE});
	}
}

TEST_CASE("execution::Movement 战斗破坏与后续规则送墓分别划分批次")
{
	Field field{};
	REQUIRE(field.modify.attach_overlays(field.host, {field.a}));
	execution::EventWindowList windows{};
	execution::Movement movement{field.world, windows};
	movement.battle_destroy(field.host);
	windows.group_from(0);
	const auto first_new = windows.size();
	movement.send_to_graveyard(field.b, {Reason::RULE});
	windows.group_from(first_new);

	constexpr std::array expected{BATTLE_DESTROYED, DESTROYED, SENT_TO_GRAVEYARD, SENT_TO_GRAVEYARD, SENT_TO_GRAVEYARD};
	const std::array cards{&field.host, &field.host, &field.host, &field.a, &field.b};
	REQUIRE(first_new == 4);
	REQUIRE(windows.size() == expected.size());
	for (std::size_t index = 0; index < expected.size(); ++index)
	{
		CHECK(windows[index].source == dsl::TriggerSource{expected[index]});
		CHECK(windows[index].payload.sole_card() == cards[index]);
		CHECK(windows[index].same_batch == (index > 0 && index < first_new));
	}
	CHECK(field.host.move_provenance().reason.contains(Reason::BATTLE_DESTROY));
	CHECK(field.a.move_provenance().reason == utility::EnumMask{Reason::RULE});
}

TEST_CASE("execution::Movement 普通移动与同一事件列表内的拒绝和重试")
{
	Field field{};
	REQUIRE(field.modify.attach_overlays(field.host, {field.b}));
	execution::PendingEventList events{};
	execution::Movement movement{field.world, events};
	movement.return_to_hand(field.a, Reason::EFFECT);
	REQUIRE(events.size() == 1);
	CHECK(events.front().code == RETURNED_TO_HAND);
	CHECK(events.front().payload.sole_card() == &field.a);
	CHECK_FALSE(movement.return_to_deck(field.b, Reason::EFFECT, domain::ReturnDeckPlacement::TOP));
	REQUIRE(events.size() == 1);
	movement.discard(field.a, Reason::RULE);
	REQUIRE(events.size() == 3);
	CHECK(events[1].code == DISCARDED);
	CHECK(events[2].code == SENT_TO_GRAVEYARD);
	CHECK(field.a.move_provenance().reason == utility::EnumMask{Reason::DISCARD, Reason::RULE});
	movement.send_to_graveyard(field.host, {Reason::RULE});
	REQUIRE(events.size() == 5);
	CHECK(events[3].payload.sole_card() == &field.host);
	CHECK(events[4].payload.sole_card() == &field.b);
	REQUIRE(movement.return_to_deck(field.b, Reason::EFFECT, domain::ReturnDeckPlacement::TOP));
	REQUIRE(events.size() == 6);
	CHECK(events.back().code == RETURNED_TO_DECK);
	CHECK(events.back().payload.sole_card() == &field.b);
	CHECK(state::Query{field.world}.deck_top(second) == &field.b);
}
