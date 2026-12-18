#include "fixture.hpp"
#include "session_checks.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::DuelSession 龙之灵庙的玩家检索顺序独立于牌序,答复对应同一实例")
{
	using Status = flow::DuelSession::Status;
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	using Search = flow::PlayerDecisionView::DeckSelectionDecision;
	constexpr domain::CardCode shrine{41620959}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 4);
	const auto alternative_dragon = deck[2];
	const auto excluded_spell = deck[3];
	setup.state.cards.at(spell).code = shrine;
	setup.state.cards.at(alternative_dragon).code = alternative;
	setup.state.cards.at(excluded_spell).code = shrine;
	// 相同卡密按句柄区分,选择玩家列表中第一张白龙,即下标1
	auto copies = deck;
	std::erase(copies, alternative_dragon);
	std::erase(copies, excluded_spell);
	std::ranges::sort(copies);
	const auto selected_dragon = copies.front();
	const auto other_dragon = copies.back();
	bool send_effect_first = false;
	bool send_second = false;
	SUBCASE("选择指定白龙后放弃追加送墓") {}
	SUBCASE("反转牌序后仍选择同一张白龙")
	{
		std::ranges::reverse(deck);
	}
	SUBCASE("先送墓青眼亚白龙,没有第二次选择")
	{
		send_effect_first = true;
	}
	SUBCASE("继续送墓青眼亚白龙")
	{
		send_second = true;
	}
	flow::DuelSession session{74, *cards, config};
	flow::DuelSession authority{75, *cards, config};
	flow::PlayerViewBuilder builder{first};
	flow::PlayerViewBuilder opponent{domain::Player::SECOND};
	for (auto* duel: {&session, &authority})
	{
		REQUIRE(duel->restore(setup).has_value());
		REQUIRE(checked_status(duel->start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = shrine, .index = 0}}})) == Status::WAITING);
	}
	const auto check_final = [&]()
	{
		const auto actual = session.snapshot().value();
		const auto expected = authority.snapshot().value();
		CHECK(session.hash() == authority.hash());
		CHECK(actual.random_sequence == expected.random_sequence);
		CHECK(actual.state.player_boards[0].deck_zones == expected.state.player_boards[0].deck_zones);
		CHECK_FALSE(session.pending_view(builder).value().has_value());
	};
	const auto request = authority.pending().value();
	const auto before = session.hash();
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto prompt = session.pending_view(builder).value().value();
	const auto& search = std::get<Search>(prompt.payload);
	CHECK(prompt.player == first);
	CHECK(search.min == 1);
	CHECK(search.max == 1);
	std::vector<domain::CardCode> expected_codes(deck.size() - 1, dragon);
	expected_codes.front() = alternative;
	REQUIRE(search.candidates == expected_codes);
	CHECK_FALSE(session.reply_view(domain::Player::SECOND, prompt.id, {0}).has_value());
	CHECK_FALSE(session.reply_view(first, request.id, {0}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {1, 1}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {search.candidates.size()}).has_value());
	const auto repeated = session.pending_view(builder).value().value();
	CHECK(repeated.id == prompt.id);
	CHECK(std::get<Search>(repeated.payload).candidates == search.candidates);
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == prompt.id);

	// 权威请求中的实例下标仅在本次选择内有效
	const auto index_of = [](const Selection& selection, const flow::Handle handle) -> std::size_t
	{
		const auto found = std::ranges::find(selection.candidates, handle);
		REQUIRE(found != selection.candidates.end());
		return static_cast<std::size_t>(found - selection.candidates.begin());
	};
	const auto& selection = std::get<Selection>(request.payload);
	CHECK(std::get<Selection>(session.pending()->payload).candidates == selection.candidates);
	CHECK(selection.min == 1);
	CHECK(selection.max == 1);
	REQUIRE(selection.candidates.size() == deck.size() - 1);
	CHECK_FALSE(std::ranges::contains(selection.candidates, excluded_spell));
	CHECK(std::ranges::contains(selection.candidates, other_dragon));
	if (send_effect_first)
	{
		const auto index = index_of(selection, alternative_dragon);
		REQUIRE(checked_status(authority.reply(first, request.id, {index})) == Status::IDLE);
		REQUIRE(checked_status(session.reply_view(first, prompt.id, {0})) == Status::IDLE);
		check_final();
		CHECK_FALSE(session.pending().has_value());
		const auto final = session.snapshot().value();
		CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - 1);
		return;
	}

	const auto index = index_of(selection, selected_dragon);
	CAPTURE(index);
	REQUIRE(checked_status(authority.reply(first, request.id, {index})) == Status::WAITING);
	REQUIRE(checked_status(session.reply_view(first, prompt.id, {1})) == Status::WAITING);
	CHECK(session.hash() == authority.hash());
	const auto second = authority.pending().value();
	REQUIRE(second.id != request.id);
	const auto& next = std::get<Selection>(second.payload);
	CHECK(next.min == 0);
	CHECK(next.max == 1);
	CHECK(next.candidates.size() == selection.candidates.size() - 1);
	CHECK_FALSE(std::ranges::contains(next.candidates, selected_dragon));
	CHECK(std::ranges::contains(next.candidates, other_dragon));
	CHECK_FALSE(std::ranges::contains(next.candidates, excluded_spell));
	CHECK(std::get<Selection>(session.pending()->payload).candidates == next.candidates);
	CHECK_FALSE(session.reply_view(first, prompt.id, {0}).has_value());
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto second_view = session.pending_view(builder).value().value();
	REQUIRE(second_view.id != prompt.id);
	const auto& additional = std::get<Search>(second_view.payload);
	CHECK(additional.min == 0);
	CHECK(additional.max == 1);
	expected_codes.pop_back();
	CHECK(additional.candidates == expected_codes);
	CHECK(session.take_disclosures().empty());
	for (auto* viewer: {&builder, &opponent})
	{
		const auto view = session.player_view(*viewer).value();
		const auto& pile = find_zone(view, first, domain::Zone::DECK);
		CHECK(pile.count == deck.size() - 1);
		CHECK(pile.cards.empty());
		const auto& grave = find_zone(view, first, domain::Zone::GRAVEYARD).cards;
		REQUIRE(grave.size() == 1);
		CHECK(grave.front().code == dragon);
	}
	std::vector<std::size_t> answer;
	std::vector<std::size_t> view_answer;
	if (send_second)
	{
		answer.push_back(index_of(next, alternative_dragon));
		view_answer.push_back(0);
	}
	REQUIRE(checked_status(authority.reply(first, second.id, std::move(answer))) == Status::IDLE);
	REQUIRE(checked_status(session.reply_view(first, second_view.id, std::move(view_answer))) == Status::IDLE);
	CHECK_FALSE(session.reply_view(first, second_view.id, {}).has_value());
	check_final();
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(selected_dragon).placement) == domain::Zone::GRAVEYARD);
	CHECK(domain::zone_of(final.state.cards.at(other_dragon).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == (send_second ? domain::Zone::GRAVEYARD : domain::Zone::DECK));
	CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - (send_second ? 2 : 1));
}

TEST_CASE("flow::DuelSession 龙觉醒旋律允许选择两张同名卡,拒绝重复选择同一实例")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode melody{48800175}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{melody, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto spell = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	setup.state.cards.at(spell).code = melody;
	auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 3);
	std::ranges::sort(deck, std::greater{});
	setup.state.cards.at(deck.back()).code = alternative;
	flow::DuelSession session{77, *cards, config};
	flow::PlayerViewBuilder builder{first};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = melody, .index = 0}}})) == Status::WAITING);
	const auto cost = session.pending_view(builder).value().value();
	REQUIRE(checked_status(session.reply_view(first, cost.id, {0})) == Status::WAITING);
	const auto prompt = session.pending_view(builder).value().value();
	const auto& search = std::get<flow::PlayerDecisionView::DeckSelectionDecision>(prompt.payload);
	REQUIRE(search.max == 2);
	REQUIRE(search.candidates.size() == deck.size());
	CHECK(search.candidates.front() == alternative);
	CHECK(search.candidates[1] == dragon);
	CHECK(search.candidates[2] == dragon);
	const auto before = session.hash();
	CHECK_FALSE(session.reply_view(first, prompt.id, {1, 1}).has_value());
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == prompt.id);
	REQUIRE(checked_status(session.reply_view(first, prompt.id, {2, 1})) == Status::IDLE);
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(deck.back()).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 2]).placement) == domain::Zone::HAND);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 3]).placement) == domain::Zone::HAND);
}

TEST_CASE("flow::DuelSession 限定检索在弃牌前检查候选,仅向对手展示实际入手的卡")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode search_spell{70500073}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{search_spell, plain_monster, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	setup.state.cards.at(spell).code = search_spell;
	const auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 2);
	flow::DuelSession session{78, *cards, config};
	const flow::ActivateAction action{spell, {.code = search_spell, .index = 0}};

	SUBCASE("只有对方牌组有候选,己方无法发动")
	{
		REQUIRE(session.restore(setup).has_value());
		const auto before = session.hash();
		const auto entries = session.expand(flow::CatalogAction::ACTIVATE).value();
		CHECK(std::ranges::none_of(entries, &flow::CatalogEntry::available));
		CHECK_FALSE(session.start(flow::CatalogActionPayload{action}).has_value());
		CHECK_FALSE(session.pending().has_value());
		CHECK(session.hash() == before);
		CHECK(session.take_disclosures().empty());
	}

	SUBCASE("有候选时必须检索一至两张")
	{
		setup.state.cards.at(deck.front()).code = dragon;
		std::vector<domain::CardCode> candidates{dragon};
		std::vector<std::size_t> answer{0};
		std::vector<domain::CardCode> expected{dragon};
		SUBCASE("仅有一张候选") {}
		SUBCASE("两张候选")
		{
			setup.state.cards.at(deck.back()).code = alternative;
			candidates = {alternative, dragon};
			SUBCASE("只选一张")
			{
				answer = {1};
			}
			SUBCASE("逆序选择两张")
			{
				answer = {1, 0};
				expected.push_back(alternative);
			}
		}
		REQUIRE(session.restore(setup).has_value());
		flow::PlayerViewBuilder owner{first};
		flow::PlayerViewBuilder opponent{domain::Player::SECOND};
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{action})) == Status::WAITING);
		const auto cost = session.pending_view(owner).value().value();
		REQUIRE(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(cost.payload));
		CHECK(session.take_disclosures().empty());
		REQUIRE(checked_status(session.reply_view(first, cost.id, {0})) == Status::WAITING);
		const auto prompt = session.pending_view(owner).value().value();
		const auto& search = std::get<flow::PlayerDecisionView::DeckSelectionDecision>(prompt.payload);
		CHECK(search.min == 1);
		CHECK(search.max == 2);
		CHECK(search.candidates == candidates);
		CHECK_FALSE(session.pending_view(opponent).value().has_value());
		const auto before = session.hash();
		CHECK_FALSE(session.reply_view(first, prompt.id, {}).has_value());
		CHECK(session.hash() == before);
		CHECK(session.pending().value().id == prompt.id);
		CHECK(session.take_disclosures().empty());
		REQUIRE(checked_status(session.reply_view(first, prompt.id, std::move(answer))) == Status::IDLE);

		const auto disclosures = session.take_disclosures();
		REQUIRE(disclosures.size() == 1);
		CHECK(session.take_disclosures().empty());
		const auto own = session.player_view(owner, disclosures).value();
		const auto other = session.player_view(opponent, disclosures).value();
		CHECK(own.disclosures.empty());
		REQUIRE(other.disclosures.size() == 1);
		CHECK(other.disclosures.front().cards == expected);
		const auto& visible = find_zone(own, first, domain::Zone::HAND).cards;
		CHECK(visible.size() == hand.size() - 2 + expected.size());
		for (const auto code: expected)
		{
			CHECK(std::ranges::contains(visible, code, &flow::PlayerView::Card::code));
		}
		const auto& hidden = find_zone(other, first, domain::Zone::HAND);
		CHECK(hidden.count == visible.size());
		CHECK(hidden.cards.empty());
		CHECK(session.player_view(opponent).value().disclosures.empty());
	}
}
