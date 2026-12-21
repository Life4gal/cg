#include "fixture.hpp"
#include "session_checks.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::DuelSession 在选择等待期间提供有序展示记录")
{
	using Status = flow::SessionStatus;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.seed = 23;
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel baseline{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);

	auto snapshot = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	REQUIRE(hand.size() >= 3);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	snapshot.state.cards.at(spell).code = reveal_spell;

	flow::DuelSession session{71, fixture.cards(), config};
	REQUIRE(session.restore(snapshot).has_value());
	flow::PlayerSession first_player{session, first};
	flow::PlayerSession second_player{session, second};
	const auto initial = first_player.view().value();
	const auto opposing = second_player.view().value();
	const auto& visible_hand = find_zone(initial, first, domain::Zone::HAND).cards;
	CHECK(std::ranges::find(visible_hand, reveal_spell, &flow::PlayerView::Card::code) != visible_hand.end());
	CHECK(find_zone(opposing, first, domain::Zone::HAND).count == hand.size());
	CHECK(find_zone(opposing, first, domain::Zone::HAND).cards.empty());
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = reveal_spell, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);

	const auto selection = session.pending().value();
	REQUIRE(selection.player == first);
	REQUIRE(std::holds_alternative<flow::DecisionRequest::CardSelectionDecision>(selection.payload));

	SUBCASE("成功恢复快照后丢弃旧状态线尚未取出的展示")
	{
		REQUIRE(checked_status(session.reply(first, selection.id, {0})) == Status::IDLE);
		REQUIRE(session.restore(snapshot).has_value());
		CHECK(session.take_disclosures().empty());
	}

	SUBCASE("等待时双方复用同一批展示,重复查询保留待答问题")
	{
		const auto before = session.hash();
		CHECK_FALSE(session.restore(snapshot).has_value());
		CHECK(first_player.view().value().disclosures.empty());
		const auto prompt = first_player.pending().value().value();
		const auto& options = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
		CHECK(prompt.id == selection.id);
		CHECK_FALSE(second_player.pending().value().has_value());
		REQUIRE(options.candidates.size() == hand.size() - 1);
		for (std::size_t i = 0; i < options.candidates.size(); ++i)
		{
			const auto& location = std::get<flow::CardLocation>(options.candidates[i]);
			CHECK(location.player == first);
			CHECK(location.zone == domain::Zone::HAND);
			CHECK(location.index == i);
			CHECK_FALSE(location.column.has_value());
		}
		const auto disclosures = session.take_disclosures();
		REQUIRE(disclosures.size() == 2);
		CHECK(disclosures.front().viewers.contains(first));
		CHECK(disclosures.front().viewers.contains(second));
		CHECK(disclosures.front().cards == std::vector<domain::CardCode>(hand.size() - 1, plain_monster));
		CHECK_FALSE(disclosures.back().viewers.contains(first));
		CHECK(disclosures.back().viewers.contains(second));
		CHECK(session.take_disclosures().empty());

		const auto own = first_player.view(disclosures).value();
		const auto other = second_player.view(disclosures).value();
		REQUIRE(own.disclosures.size() == 1);
		CHECK(own.disclosures.front().cards == disclosures.front().cards);
		REQUIRE(other.disclosures.size() == 2);
		CHECK(other.disclosures.front().viewers.contains(first));
		CHECK_FALSE(other.disclosures.back().viewers.contains(first));
		CHECK(other.disclosures.back().cards == disclosures.back().cards);
		CHECK(find_zone(own, first, domain::Zone::HAND).cards.size() == hand.size() - 1);
		CHECK(find_zone(own, second, domain::Zone::HAND).cards.empty());
		CHECK(find_zone(other, first, domain::Zone::HAND).cards.empty());
		CHECK_FALSE(find_zone(other, second, domain::Zone::HAND).cards.empty());
		CHECK(second_player.view().value().disclosures.empty());
		CHECK(session.hash() == before);
		CHECK(session.pending().value().id == selection.id);
		CHECK(checked_status(session.reply(first, selection.id, {0})) == Status::IDLE);
	}
}

TEST_CASE("flow::DuelSession 旋风选择对方两张盖卡,只公开结算破坏的那一张")
{
	using Status = flow::SessionStatus;
	constexpr domain::CardCode cyclone{5318639}, raigeki{12580477}, dark_hole{53129443}, dragon{89631139};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr auto left = domain::FieldColumn::C2;
	constexpr auto right = domain::FieldColumn::C5;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{cyclone, raigeki, dark_hole, dragon});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto source = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	setup.state.cards.at(source).code = cyclone;
	const auto hand = hand_of(baseline, second);
	const auto set = [&](const std::size_t index, const domain::FieldColumn column, const domain::CardCode code)
	{
		const auto handle = baseline.handles().handle_of(hand.at(index)).value();
		auto& card = setup.state.cards.at(handle);
		card.code = code;
		card.placement = domain::SpellTrapPlacement{column, domain::Position::FACE_DOWN_DEFENSE};
	};
	auto left_code = raigeki;
	auto right_code = dark_hole;
	SUBCASE("右侧盖放黑洞") {}
	SUBCASE("交换两张盖卡身份")
	{
		std::swap(left_code, right_code);
	}
	set(0, left, left_code);
	set(1, right, right_code);
	flow::DuelSession session{73, *cards, config};
	flow::PlayerSession participant{session, first};
	flow::PlayerSession opponent{session, second};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{source, {.code = cyclone, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto before = session.hash();
	CHECK_FALSE(opponent.pending().value().has_value());
	const auto request = participant.pending().value().value();
	REQUIRE(request.player == first);
	const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(request.payload);
	CHECK(selection.min == 1);
	CHECK(selection.max == 1);
	REQUIRE(selection.candidates.size() == 2);
	const flow::CardLocation left_slot{second, domain::Zone::SPELL_TRAP, left, std::nullopt};
	const flow::CardLocation right_slot{second, domain::Zone::SPELL_TRAP, right, std::nullopt};
	CHECK(std::ranges::contains(selection.candidates, flow::PlayerDecisionView::SelectionCard{left_slot}));
	const auto chosen = std::ranges::find(selection.candidates, flow::PlayerDecisionView::SelectionCard{right_slot});
	REQUIRE(chosen != selection.candidates.end());
	const auto index = static_cast<std::size_t>(chosen - selection.candidates.begin());
	const auto waiting = participant.view(session.take_disclosures()).value();
	CHECK(waiting.disclosures.empty());
	for (const auto column: {left, right})
	{
		const auto& slot = find_slot(waiting, second, domain::Zone::SPELL_TRAP, column);
		REQUIRE(slot.card.has_value());
		CHECK(slot.card->position == domain::Position::FACE_DOWN_DEFENSE);
		CHECK_FALSE(slot.card->code.has_value());
	}
	CHECK_FALSE(opponent.reply(request.id, {index}).has_value());
	// 重连后只凭当前玩家的待答视图,仍能以同一下标选择C5
	flow::PlayerSession reconnected{session, first};
	const auto repeated = reconnected.pending().value().value();
	CHECK(repeated.id == request.id);
	CHECK(std::get<flow::PlayerDecisionView::CardSelectionDecision>(repeated.payload).candidates == selection.candidates);
	CHECK(session.hash() == before);
	REQUIRE(checked_status(participant.reply(request.id, {index})) == Status::IDLE);
	CHECK_FALSE(participant.pending().value().has_value());
	const auto resolved = participant.view(session.take_disclosures()).value();
	CHECK(resolved.disclosures.empty());
	CHECK_FALSE(find_slot(resolved, second, domain::Zone::SPELL_TRAP, right).card.has_value());
	const auto& remaining = find_slot(resolved, second, domain::Zone::SPELL_TRAP, left).card;
	REQUIRE(remaining.has_value());
	CHECK_FALSE(remaining->code.has_value());
	const auto& graveyard = find_zone(resolved, second, domain::Zone::GRAVEYARD).cards;
	REQUIRE(graveyard.size() == 1);
	CHECK(graveyard.front().code == right_code);
}

TEST_CASE("flow::DuelSession 月之书盖回后重连沿用视角记忆,恢复快照后显式重置")
{
	using Status = flow::SessionStatus;
	constexpr domain::CardCode moon{14087893};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr auto column = domain::FieldColumn::C3;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, moon});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.seed = 42;
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto spell = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	const auto target = baseline.handles().handle_of(hand_of(baseline, second).front()).value();
	setup.state.cards.at(spell).code = moon;
	setup.state.cards.at(target).placement = domain::MonsterPlacement{column, domain::Position::FACE_UP_ATTACK};

	flow::DuelSession session{72, *cards, config};
	REQUIRE(session.restore(setup).has_value());
	flow::PlayerSession participant{session, first};
	const auto monster = [&]() -> flow::PlayerView::Card
	{
		const auto view = participant.view().value();
		return find_slot(view, second, domain::Zone::MONSTER, column).card.value();
	};
	CHECK(monster().code == plain_monster);
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = moon, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto selection = session.pending().value();
	REQUIRE(std::get<flow::DecisionRequest::CardSelectionDecision>(selection.payload).candidates == std::vector{target});
	CHECK(monster().position == domain::Position::FACE_UP_ATTACK);
	REQUIRE(checked_status(session.reply(first, selection.id, {0})) == Status::IDLE);
	const auto covered = monster();
	CHECK(covered.position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK(covered.code == plain_monster);
	// 同局重连时,用原构建器重新生成视图。
	CHECK(monster().code == plain_monster);

	const auto snapshot = session.snapshot().value();
	REQUIRE(session.restore(snapshot).has_value());
	participant.reset();
	const auto restored = monster();
	CHECK(restored.position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK_FALSE(restored.code.has_value());
}

TEST_CASE("flow::PlayerViewBuilder 按双方视角过滤身份并跟踪场上已知卡")
{
	const Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[std::to_underlying(domain::Player::FIRST)] = make_deck(10, plain_monster);
	config.decks[std::to_underlying(domain::Player::SECOND)] = make_deck(10, ignition_monster);
	config.extra_decks[std::to_underlying(domain::Player::FIRST)] = {plain_monster};
	config.extra_decks[std::to_underlying(domain::Player::SECOND)] = {ignition_monster};
	config.seed = 1234;
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	flow::PlayerViewBuilder first_view{domain::Player::FIRST};
	flow::PlayerViewBuilder second_view{domain::Player::SECOND};
	const auto first = first_view.build(duel);

	CHECK(first.viewer == domain::Player::FIRST);
	CHECK(first.initialized);
	CHECK(first.life_points == std::array<std::int32_t, 2>{8000, 8000});
	CHECK(first.field.size() == 24);
	CHECK_FALSE(find_slot(first, domain::Player::FIRST, domain::Zone::MONSTER, domain::FieldColumn::C1).card.has_value());
	CHECK_FALSE(find_slot(first, domain::Player::SECOND, domain::Zone::SPELL_TRAP, domain::FieldColumn::C5).card.has_value());
	CHECK_FALSE(find_slot(first, std::nullopt, domain::Zone::EXTRA_MONSTER, domain::FieldColumn::EX1).card.has_value());
	CHECK_FALSE(find_slot(first, domain::Player::FIRST, domain::Zone::FIELD_SPELL, std::nullopt).card.has_value());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::HAND).cards.size() == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::HAND).cards.empty());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::DECK).cards.empty());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::DECK).count == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::DECK).count == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::HAND).count == 5);
	REQUIRE(find_zone(first, domain::Player::FIRST, domain::Zone::EXTRA_DECK).cards.size() == 1);
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::EXTRA_DECK).cards.front().code == plain_monster);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::EXTRA_DECK).cards.empty());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::HAND).cards.front().code == plain_monster);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	const auto field_handle = duel.handles().handle_of(opponent_hand.front());
	REQUIRE(field_handle.has_value());
	auto snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK};
	const auto extra = duel.handles().handle_of(opponent_hand.at(1)).value();
	snapshot.state.cards.at(extra).placement = domain::ExtraMonsterPlacement{domain::FieldColumn::EX1, domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());

	const auto first_after_reveal = first_view.build(duel);
	const auto second_after_reveal = second_view.build(duel);
	const auto& shared = find_slot(first_after_reveal, std::nullopt, domain::Zone::EXTRA_MONSTER, domain::FieldColumn::EX1);
	REQUIRE(shared.card.has_value());
	CHECK(shared.card->controller == domain::Player::SECOND);
	CHECK_FALSE(shared.card->code.has_value());
	CHECK(find_slot(second_after_reveal, std::nullopt, domain::Zone::EXTRA_MONSTER, domain::FieldColumn::EX1).card.value().code == ignition_monster);
	REQUIRE(find_zone(second_after_reveal, domain::Player::SECOND, domain::Zone::EXTRA_DECK).cards.size() == 1);
	CHECK(find_zone(second_after_reveal, domain::Player::SECOND, domain::Zone::EXTRA_DECK).cards.front().code == ignition_monster);
	CHECK(find_zone(second_after_reveal, domain::Player::FIRST, domain::Zone::EXTRA_DECK).cards.empty());
	const auto& revealed_slot = find_slot(first_after_reveal, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(revealed_slot.card.has_value());
	CHECK(revealed_slot.card->code == ignition_monster);
	CHECK(find_slot(second_after_reveal, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card->code == ignition_monster);

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto still_known = first_view.build(duel);
	const auto& still_known_slot = find_slot(still_known, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(still_known_slot.card.has_value());
	CHECK(still_known_slot.card->position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK(still_known_slot.card->code == ignition_monster);

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).move_provenance.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C4, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto moved_away_and_back = first_view.build(duel);
	const auto& returned_same_slot = find_slot(moved_away_and_back, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(returned_same_slot.card.has_value());
	CHECK_FALSE(returned_same_slot.card->code.has_value());

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C4, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto changed_slot = first_view.build(duel);
	const auto& changed_slot_card = find_slot(changed_slot, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C4).card;
	REQUIRE(changed_slot_card.has_value());
	CHECK_FALSE(changed_slot_card->code.has_value());

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto returned_slot = first_view.build(duel);
	const auto& returned_slot_card = find_slot(returned_slot, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card;
	REQUIRE(returned_slot_card.has_value());
	CHECK_FALSE(returned_slot_card->code.has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto grave_handle = duel.handles().handle_of(first_hand.front());
	const auto banished_handle = duel.handles().handle_of(first_hand.back());
	REQUIRE(grave_handle.has_value());
	REQUIRE(banished_handle.has_value());
	snapshot = duel.snapshot();
	snapshot.state.cards.at(*grave_handle).placement = domain::GraveyardPlacement{.index = 0};
	snapshot.state.cards.at(*banished_handle).placement = domain::BanishedPlacement{.index = 0, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());

	const auto public_piles = first_view.build(duel);
	const auto opposing_public_piles = second_view.build(duel);
	CHECK(find_zone(public_piles, domain::Player::FIRST, domain::Zone::GRAVEYARD).cards.front().code == plain_monster);
	CHECK(find_zone(opposing_public_piles, domain::Player::FIRST, domain::Zone::GRAVEYARD).cards.front().code == plain_monster);
	CHECK(find_zone(public_piles, domain::Player::FIRST, domain::Zone::BANISHED).cards.front().code == plain_monster);
	CHECK_FALSE(find_zone(opposing_public_piles, domain::Player::FIRST, domain::Zone::BANISHED).cards.front().code.has_value());

	const execution::Disclosure disclosure{.viewers = {domain::Player::SECOND}, .cards = {plain_monster, ignition_monster}};
	CHECK(first_view.build(duel, std::span{&disclosure, 1}).disclosures.empty());
	const auto received = second_view.build(duel, std::span{&disclosure, 1});
	REQUIRE(received.disclosures.size() == 1);
	CHECK(received.disclosures.front().cards == std::vector<domain::CardCode>{plain_monster, ignition_monster});

	first_view.reset();
	const auto reset_view = first_view.build(duel);
	const auto& reset_slot_card = find_slot(reset_view, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card;
	REQUIRE(reset_slot_card.has_value());
	CHECK_FALSE(reset_slot_card->code.has_value());
}
