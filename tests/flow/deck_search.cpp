#include "fixture.hpp"
#include "session_checks.hpp"

#include <sstream>

#include <cg/flow/match_record.hpp>

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

namespace
{
	// 从原牌序移除指定实例,用检索前快照的随机源独立切洗一次
	auto check_deck_after_search(const flow::Snapshot& before, const flow::Snapshot& after, const flow::handles_type& removed) -> void
	{
		auto expected = before.state.player_boards[0].deck_zones;
		for (const auto card: removed)
		{
			REQUIRE(std::erase(expected, card) == 1);
		}

		std::mt19937_64 random{};
		std::istringstream input{before.random_sequence};
		REQUIRE(static_cast<bool>(input >> random));
		if (!removed.empty())
		{
			std::ranges::shuffle(expected, random);
		}
		std::ostringstream output{};
		output << random;
		CHECK(after.random_sequence == output.str());
		CHECK(after.state.player_boards[0].deck_zones == expected);
		CHECK(after.state.player_boards[1].deck_zones == before.state.player_boards[1].deck_zones);
	}
}

TEST_CASE("flow::DuelSession 龙之灵庙的玩家检索顺序独立于牌序,答复对应同一实例")
{
	using Status = flow::SessionStatus;
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	using Search = flow::PlayerDecisionView::CardSelectionDecision;
	constexpr domain::CardCode shrine{41620959}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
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
	flow::PlayerSession participant{session, first};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	for (auto* duel: {&session, &authority})
	{
		REQUIRE(duel->restore(setup).has_value());
		REQUIRE(checked_status(duel->start(flow::DuelAction{flow::ActivateAction{spell, {.code = shrine, .index = 0}}})) == Status::WAITING);
		REQUIRE(checked_status(place_hand_spell(*duel)) == Status::WAITING);
	}
	const auto check_final = [&]()
	{
		const auto actual = session.snapshot().value();
		const auto expected = authority.snapshot().value();
		CHECK(session.hash() == authority.hash());
		CHECK(actual.random_sequence == expected.random_sequence);
		CHECK(actual.state.player_boards[0].deck_zones == expected.state.player_boards[0].deck_zones);
		CHECK_FALSE(participant.pending().value().has_value());

		flow::DuelSession restored{76, *cards, config};
		REQUIRE(restored.restore(actual).has_value());
		const auto snapshot = restored.snapshot().value();
		CHECK(restored.hash() == session.hash());
		CHECK(snapshot.random_sequence == actual.random_sequence);
		CHECK(snapshot.state.player_boards[0].deck_zones == actual.state.player_boards[0].deck_zones);
	};
	const auto request = authority.pending().value();
	const auto before = session.hash();
	CHECK_FALSE(opponent.pending().value().has_value());
	const auto prompt = participant.pending().value().value();
	const auto& search = std::get<Search>(prompt.payload);
	CHECK(prompt.player == first);
	CHECK(search.min == 1);
	CHECK(search.max == 1);
	Search::candidates_type expected_codes(deck.size() - 1, flow::PlayerDecisionView::DeckCard{dragon});
	expected_codes.front() = flow::PlayerDecisionView::DeckCard{alternative};
	REQUIRE(search.candidates == expected_codes);
	CHECK_FALSE(opponent.reply(prompt.id, {0}).has_value());
	CHECK_FALSE(participant.reply(request.id, {0}).has_value());
	CHECK_FALSE(participant.reply(prompt.id, {}).has_value());
	CHECK_FALSE(participant.reply(prompt.id, {1, 1}).has_value());
	CHECK_FALSE(participant.reply(prompt.id, {search.candidates.size()}).has_value());
	const auto repeated = participant.pending().value().value();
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
		REQUIRE(checked_status(participant.reply(prompt.id, {0})) == Status::IDLE);
		check_final();
		CHECK_FALSE(session.pending().has_value());
		const auto final = session.snapshot().value();
		CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - 1);
		check_deck_after_search(setup, final, {alternative_dragon});
		return;
	}

	const auto index = index_of(selection, selected_dragon);
	CAPTURE(index);
	REQUIRE(checked_status(authority.reply(first, request.id, {index})) == Status::WAITING);
	REQUIRE(checked_status(participant.reply(prompt.id, {1})) == Status::WAITING);
	CHECK(session.hash() == authority.hash());
	const auto second = authority.pending().value();
	REQUIRE(second.id != request.id);
	const auto& next = std::get<Selection>(second.payload);
	CHECK(next.min == 0);
	CHECK(next.max == 1);
	CHECK(next.candidates.size() == selection.candidates.size() - 1);
	// 两次送墓属于同一段处理,第二次询问仍沿用移除第一张后的牌序
	auto remaining = selection.candidates;
	std::erase(remaining, selected_dragon);
	CHECK(next.candidates == remaining);
	CHECK_FALSE(std::ranges::contains(next.candidates, selected_dragon));
	CHECK(std::ranges::contains(next.candidates, other_dragon));
	CHECK_FALSE(std::ranges::contains(next.candidates, excluded_spell));
	CHECK(std::get<Selection>(session.pending()->payload).candidates == next.candidates);
	CHECK_FALSE(participant.reply(prompt.id, {0}).has_value());
	CHECK_FALSE(opponent.pending().value().has_value());
	const auto second_view = participant.pending().value().value();
	REQUIRE(second_view.id != prompt.id);
	const auto& additional = std::get<Search>(second_view.payload);
	CHECK(additional.min == 0);
	CHECK(additional.max == 1);
	expected_codes.pop_back();
	CHECK(additional.candidates == expected_codes);
	CHECK(session.take_disclosures().empty());
	for (auto* viewer: {&participant, &opponent})
	{
		const auto view = viewer->view().value();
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
	REQUIRE(checked_status(participant.reply(second_view.id, std::move(view_answer))) == Status::IDLE);
	CHECK_FALSE(participant.reply(second_view.id, {}).has_value());
	check_final();
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(selected_dragon).placement) == domain::Zone::GRAVEYARD);
	CHECK(domain::zone_of(final.state.cards.at(other_dragon).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == (send_second ? domain::Zone::GRAVEYARD : domain::Zone::DECK));
	CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - (send_second ? 2 : 1));
	flow::handles_type removed{selected_dragon};
	if (send_second)
	{
		removed.push_back(alternative_dragon);
	}
	check_deck_after_search(setup, final, removed);
}

TEST_CASE("flow::DuelSession 龙觉醒旋律允许选择两张同名卡,拒绝重复选择同一实例")
{
	using Status = flow::SessionStatus;
	constexpr domain::CardCode melody{48800175}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TempDirectory directory{"cg-melody-unknown"};
	constexpr domain::CardCode unknown_attack{70200042}, unknown_defense{70200043};
	write_script(directory.path(), "70200042.json", R"({"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":8,"attack":"?","defense":0}}})");
	write_script(directory.path(), "70200043.json", R"({"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":8,"attack":3000,"defense":"?"}}})");
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{melody, dragon, alternative, unknown_attack, unknown_defense});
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
	std::size_t excluded = 0;
	SUBCASE("只有合法候选") {}
	SUBCASE("跳过问号攻击力或守备力，继续检索其他龙族")
	{
		REQUIRE(deck.size() >= 5);
		setup.state.cards.at(deck[0]).code = unknown_attack;
		setup.state.cards.at(deck[1]).code = unknown_defense;
		excluded = 2;
	}
	flow::DuelSession session{77, *cards, config};
	flow::PlayerSession participant{session, first};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::DuelAction{flow::ActivateAction{spell, {.code = melody, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto cost = participant.pending().value().value();
	REQUIRE(checked_status(participant.reply(cost.id, {0})) == Status::WAITING);
	const auto prompt = participant.pending().value().value();
	const auto& search = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
	REQUIRE(search.max == 2);
	REQUIRE(search.candidates.size() == deck.size() - excluded);
	CHECK(std::get<flow::PlayerDecisionView::DeckCard>(search.candidates.front()).code == alternative);
	CHECK(std::get<flow::PlayerDecisionView::DeckCard>(search.candidates[1]).code == dragon);
	CHECK(std::get<flow::PlayerDecisionView::DeckCard>(search.candidates[2]).code == dragon);
	const auto before = session.hash();
	CHECK_FALSE(participant.reply(prompt.id, {1, 1}).has_value());
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == prompt.id);
	REQUIRE(checked_status(participant.reply(prompt.id, {2, 1})) == Status::IDLE);
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(deck.back()).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 2]).placement) == domain::Zone::HAND);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 3]).placement) == domain::Zone::HAND);
	check_deck_after_search(setup, final, {deck[deck.size() - 2], deck[deck.size() - 3]});
}

TEST_CASE("flow::DuelSession 限定检索在弃牌前检查候选,仅向对手展示实际入手的卡")
{
	using Status = flow::SessionStatus;
	constexpr domain::CardCode search_spell{70500073}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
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
		flow::PlayerSession player{session, first};
		CHECK(player.action_context()->activations.empty());
		CHECK_FALSE(session.start(flow::DuelAction{action}).has_value());
		CHECK_FALSE(session.pending().has_value());
		CHECK(session.hash() == before);
		CHECK(session.take_disclosures().empty());
	}

	SUBCASE("有候选时必须检索一至两张")
	{
		setup.state.cards.at(deck.front()).code = dragon;
		using DeckCard = flow::PlayerDecisionView::DeckCard;
		flow::PlayerDecisionView::CardSelectionDecision::candidates_type candidates{DeckCard{dragon}};
		std::vector<std::size_t> answer{0};
		std::vector<domain::CardCode> expected{dragon};
		SUBCASE("仅有一张候选") {}
		SUBCASE("两张候选")
		{
			setup.state.cards.at(deck.back()).code = alternative;
			candidates = {DeckCard{alternative}, DeckCard{dragon}};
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
		flow::PlayerSession owner{session, first};
		flow::PlayerSession opponent{session, domain::Player::SECOND};
		REQUIRE(checked_status(session.start(flow::DuelAction{action})) == Status::WAITING);
		REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
		const auto cost = owner.pending().value().value();
		REQUIRE(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(cost.payload));
		CHECK(session.take_disclosures().empty());
		REQUIRE(checked_status(owner.reply(cost.id, {0})) == Status::WAITING);
		const auto prompt = owner.pending().value().value();
		const auto& search = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
		CHECK(search.min == 1);
		CHECK(search.max == 2);
		CHECK(search.candidates == candidates);
		CHECK_FALSE(opponent.pending().value().has_value());
		const auto before = session.hash();
		CHECK_FALSE(owner.reply(prompt.id, {}).has_value());
		CHECK(session.hash() == before);
		CHECK(session.pending().value().id == prompt.id);
		CHECK(session.take_disclosures().empty());
		REQUIRE(checked_status(owner.reply(prompt.id, std::move(answer))) == Status::IDLE);

		const auto disclosures = session.take_disclosures();
		REQUIRE(disclosures.size() == 1);
		CHECK(session.take_disclosures().empty());
		const auto own = owner.view(disclosures).value();
		const auto other = opponent.view(disclosures).value();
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
		CHECK(opponent.view().value().disclosures.empty());
	}
}

TEST_CASE("flow::DuelSession 一对一按手牌位置与牌组卡密混选,重放后继续选择同一实例的落点")
{
	using Status = flow::SessionStatus;
	using Request = flow::PlayerDecisionView;
	using Reply = flow::MatchRecord::Reply;
	constexpr domain::CardCode spell{2295440}, stone{71039903}, sage{8240199}, dragon{89631139};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell, stone, sage, dragon}).value();
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto source = baseline.handles().handle_of(hand.at(0)).value();
	const auto in_hand = baseline.handles().handle_of(hand.at(3)).value();
	setup.state.cards.at(source).code = spell;
	setup.state.cards.at(in_hand).code = stone;
	auto& deck = setup.state.player_boards[0].deck_zones;
	const auto selected = std::min(deck.at(0), deck.at(1));
	const auto other = std::max(deck.at(0), deck.at(1));
	auto from_hand = false;
	auto only_hand = false;
	SUBCASE("两张同名白石与贤士") {}
	SUBCASE("反转牌序后仍选择同一张白石")
	{
		std::ranges::reverse(deck);
	}
	SUBCASE("筛选后只剩手牌")
	{
		only_hand = true;
		from_hand = true;
	}
	SUBCASE("牌组也有候选时从手牌特召")
	{
		from_hand = true;
	}
	if (!only_hand)
	{
		setup.state.cards.at(selected).code = stone;
		setup.state.cards.at(other).code = stone;
		setup.state.cards.at(deck.at(2)).code = sage;
	}

	flow::MatchRecord record;
	flow::DuelSession session{80, cards, config, record};
	flow::PlayerSession owner{session, first};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::DuelAction{flow::ActivateAction{source, {.code = spell, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto cost = owner.pending().value().value();
	REQUIRE(checked_status(owner.reply(cost.id, {0})) == Status::WAITING);
	const auto prompt = owner.pending().value().value();
	const auto& mixed = std::get<Request::CardSelectionDecision>(prompt.payload);
	CHECK_FALSE(opponent.pending().value().has_value());
	const auto own = owner.view().value();
	const auto& visible = find_zone(own, first, domain::Zone::HAND).cards;
	const auto& location = std::get<flow::CardLocation>(mixed.candidates.at(0));
	CHECK(location == flow::CardLocation{first, domain::Zone::HAND, std::nullopt, 1});
	CHECK(visible.at(location.index.value()).code == stone);
	if (only_hand)
	{
		REQUIRE(mixed.candidates.size() == 1);
	}
	else
	{
		REQUIRE(mixed.candidates.size() == 4);
		CHECK(std::get<Request::DeckCard>(mixed.candidates[1]).code == sage);
		CHECK(std::get<Request::DeckCard>(mixed.candidates[2]).code == stone);
		CHECK(std::get<Request::DeckCard>(mixed.candidates[3]).code == stone);
	}

	const auto request = session.pending().value();
	const auto& instances = std::get<flow::DecisionRequest::CardSelectionDecision>(request.payload).candidates;
	const auto steps = record.steps.size();
	CHECK_FALSE(owner.reply(prompt.id, {}).has_value());
	CHECK_FALSE(owner.reply(prompt.id, {mixed.candidates.size()}).has_value());
	CHECK_FALSE(opponent.reply(prompt.id, {0}).has_value());
	CHECK(record.steps.size() == steps);
	const Request::CardSelectionDecision::size_type index = from_hand ? 0 : 2;
	const auto expected = from_hand ? in_hand : selected;
	REQUIRE(checked_status(owner.reply(prompt.id, {index})) == Status::WAITING);
	const auto& answer = std::get<Reply>(record.steps.back().input);
	CHECK(instances.at(answer.indices.at(0)) == expected);
	const auto replay = flow::MatchReplay::run(81, cards, record).value();
	CHECK_FALSE(flow::PlayerSession{*replay, first}.reply(session.pending()->id, {0}).has_value());
	for (auto* duel: {&session, replay.get()})
	{
		flow::PlayerSession viewer{*duel, first};
		flow::PlayerSession observer{*duel, domain::Player::SECOND};
		const auto placement = viewer.pending().value().value();
		const auto& zones = std::get<Request::FieldLocationDecision>(placement.payload);
		CHECK(zones.card == mixed.candidates[index]);
		CHECK_FALSE(observer.pending().value().has_value());
		CHECK_FALSE(viewer.reply(placement.id, {zones.candidates.size()}).has_value());
		REQUIRE(checked_status(viewer.reply(placement.id, {1})) == Status::WAITING);
		const auto position = viewer.pending().value().value();
		const auto& positions = std::get<Request::MonsterPositionDecision>(position.payload);
		CHECK(positions.card == zones.card);
		CHECK_FALSE(observer.pending().value().has_value());
		CHECK(duel->take_disclosures().empty());
		REQUIRE(checked_status(viewer.reply(position.id, {1})) == Status::IDLE);
		const auto final = duel->snapshot().value();
		const auto& monster = std::get<domain::MonsterPlacement>(final.state.cards.at(expected).placement);
		CHECK(monster.column == domain::FieldColumn::C2);
		CHECK(monster.position == domain::Position::FACE_UP_DEFENSE);
		CHECK(domain::zone_of(final.state.cards.at(other).placement) == domain::Zone::DECK);
		check_deck_after_search(setup, final, from_hand ? flow::handles_type{} : flow::handles_type{selected});
	}
	CHECK(session.hash() == replay->hash());
	CHECK(flow::MatchReplay::run(82, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::DuelSession 检索不能授权另一张牌组卡的特召询问")
{
	using Status = flow::SessionStatus;
	constexpr domain::CardCode spell{70500075};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell, plain_monster, weak_defense_monster}).value();
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, weak_defense_monster);
	flow::DuelSession session{83, cards, config};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& board = setup.state.player_boards[0];
	const auto source = board.selection_order.front();
	setup.state.cards.at(source).code = spell;
	setup.state.cards.at(board.deck_zones.front()).code = weak_defense_monster;
	REQUIRE(session.restore(setup).has_value());
	flow::PlayerSession owner{session, first};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	REQUIRE(checked_status(session.start(flow::DuelAction{flow::ActivateAction{source, {.code = spell, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto search = owner.pending().value().value();
	CHECK(std::get<flow::PlayerDecisionView::CardSelectionDecision>(search.payload).candidates == flow::PlayerDecisionView::CardSelectionDecision::candidates_type(4, flow::PlayerDecisionView::DeckCard
		{plain_monster}));
	REQUIRE(checked_status(owner.reply(search.id, {0})) == Status::WAITING);
	const auto unsupported = [&]()
	{
		const auto id = session.pending().value().id;
		CHECK_FALSE(opponent.pending().value().has_value());
		const auto view = owner.pending();
		REQUIRE_FALSE(view.has_value());
		CHECK(view.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		const auto rejected = owner.reply(id, {0});
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		CHECK(session.pending().value().id == id);
		return id;
	};
	CHECK(std::get<flow::DecisionRequest::MonsterLocationDecision>(session.pending()->payload).card == board.deck_zones.front());
	REQUIRE(checked_status(session.reply(first, unsupported(), {0})) == Status::WAITING);
	CHECK(std::holds_alternative<flow::DecisionRequest::MonsterPositionDecision>(session.pending()->payload));
	REQUIRE(checked_status(session.reply(first, unsupported(), {0})) == Status::WAITING);
	// 最后一次选卡声明了双方牌组,即使只有己方符合条件也不能按己方检索处理
	CHECK(std::holds_alternative<flow::DecisionRequest::CardSelectionDecision>(session.pending()->payload));
	REQUIRE(checked_status(session.reply(first, unsupported(), {0})) == Status::IDLE);
}

TEST_CASE("flow::PlayerSession 牌组多选穿插手牌操作后,按选择顺序逐只特召")
{
	using Status = flow::SessionStatus;
	using Request = flow::PlayerDecisionView;
	constexpr domain::CardCode spell{70500076};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell, plain_monster, weak_defense_monster}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck = make_deck(10, plain_monster);
	}
	flow::MatchRecord record;
	flow::DuelSession session{84, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& board = setup.state.player_boards[0];
	setup.state.cards.at(board.selection_order.front()).code = spell;
	setup.state.cards.at(board.deck_zones.front()).code = weak_defense_monster;
	REQUIRE(session.restore(setup).has_value());
	flow::PlayerSession owner{session, domain::Player::FIRST};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	const auto action = owner.action_context().value();
	REQUIRE(checked_status(owner.start(action.id, action.activations.at(0))) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	const auto search = owner.pending().value().value();
	const auto& choices = std::get<Request::CardSelectionDecision>(search.payload).candidates;
	REQUIRE(choices.size() == 5);
	REQUIRE(checked_status(owner.reply(search.id, {4, 0})) == Status::WAITING);
	const auto hand = owner.pending().value().value();
	CHECK(std::holds_alternative<flow::CardLocation>(std::get<Request::CardSelectionDecision>(hand.payload).candidates.front()));
	REQUIRE(checked_status(owner.reply(hand.id, {0})) == Status::WAITING);
	const auto before_summons = record.steps.back().check.random_hash;
	flow::handles_type summoned;
	for (const auto code: {weak_defense_monster, plain_monster})
	{
		// 上一只已落场时仍在同一段循环中
		CHECK(record.steps.back().check.random_hash == before_summons);
		summoned.push_back(std::get<flow::DecisionRequest::MonsterLocationDecision>(session.pending()->payload).card);
		const auto placement = owner.pending().value().value();
		const auto& location = std::get<Request::FieldLocationDecision>(placement.payload);
		CHECK(std::get<Request::DeckCard>(location.card).code == code);
		CHECK_FALSE(opponent.pending().value().has_value());
		REQUIRE(checked_status(owner.reply(placement.id, {0})) == Status::WAITING);
		const auto position = owner.pending().value().value();
		CHECK(std::get<Request::MonsterPositionDecision>(position.payload).card == location.card);
		CHECK_FALSE(opponent.pending().value().has_value());
		REQUIRE(checked_status(owner.reply(position.id, {1})) == (code == plain_monster ? Status::IDLE : Status::WAITING));
	}
	check_deck_after_search(setup, session.snapshot().value(), summoned);
	CHECK(flow::MatchReplay::run(85, cards, record).value()->hash() == session.hash());
}
