#include <algorithm>
#include <array>
#include <ranges>
#include <variant>

#include <cg/flow/match_record.hpp>

#include "support.hpp"
#include "flow/session_checks.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using test::checked_status;
	using Status = flow::DuelSession::Status;
	using Action = flow::CatalogAction;
	using View = flow::PlayerActionView;
}

TEST_CASE("flow::Match 中途快照恢复后手牌候选下标仍指向相同实例")
{
	constexpr domain::CardCode card{70500072};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{card}).value();
	flow::DuelConfig config{};
	config.seed = 42;
	config.decks[0].assign(10, card);
	config.decks[1].assign(10, card);
	flow::DuelSession live{11, cards, config};
	flow::DuelSession restored{12, cards, config};
	REQUIRE(checked_status(live.initialize()) == Status::IDLE);
	for (int i = 0; i < 2; ++i)
	{
		REQUIRE(checked_status(live.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
	}
	REQUIRE(restored.restore(live.snapshot().value()).has_value());
	const auto action = live.expand(Action::ACTIVATE).value().front().action;
	REQUIRE(checked_status(live.start(action)) == Status::WAITING);
	REQUIRE(checked_status(restored.start(action)) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(live)) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(restored)) == Status::WAITING);
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	const auto original = live.pending().value();
	const auto replay = restored.pending().value();
	CHECK(std::get<Selection>(original.payload).candidates == std::get<Selection>(replay.payload).candidates);
}

TEST_CASE("flow::MatchReplay 权威会话只记录已接受的输入,非法动作保留原目录轮次")
{
	constexpr domain::CardCode reveal{70500072};
	constexpr auto player = domain::Player::FIRST;
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reveal}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, reveal);
	}

	flow::MatchRecord record;
	const flow::CatalogActionPayload invalid{flow::DeclareAttackAction{flow::Handle{}, std::nullopt}};
	{
		flow::DuelSession session{40, cards, config, record};
		CHECK_FALSE(session.current_status().has_value());
		CHECK_FALSE(session.start(invalid).has_value());
		CHECK(record.steps.empty());
		REQUIRE(checked_status(session.initialize()) == Status::IDLE);
		CHECK_FALSE(session.initialize().has_value());
		for (int i = 0; i < 2; ++i)
		{
			REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
		}

		flow::PlayerSession viewer{session, player};
		const auto options = viewer.expand(Action::ACTIVATE).value().value();
		const auto rejected = session.start(invalid);
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::INVALID_TARGET);
		CHECK(viewer.expand(Action::ACTIVATE).value().value() == options);
		REQUIRE(record.steps.size() == 3);

		const auto activate = session.expand(Action::ACTIVATE).value().front().action;
		REQUIRE(checked_status(session.start(activate)) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
		const auto prompt = session.pending().value();
		CHECK_FALSE(session.start(activate).has_value());
		CHECK_FALSE(session.reply(domain::opponent_of(player), prompt.id, {1}).has_value());
		CHECK_FALSE(session.reply(player, prompt.id, {}).has_value());
		CHECK(session.current_status() == Status::WAITING);
		REQUIRE(record.steps.size() == 5);
		REQUIRE(checked_status(session.reply(player, prompt.id, {1})) == Status::IDLE);
		CHECK_FALSE(session.reply(player, prompt.id, {1}).has_value());
		REQUIRE(record.steps.size() == 6);
		CHECK(std::get<flow::CatalogActionPayload>(record.steps[3].input) == activate);
		CHECK(std::get<flow::MatchRecord::Reply>(record.steps[4].input).decision == execution::Decision::Kind::SPELL_TRAP_LOCATION);
		const auto& answer = std::get<flow::MatchRecord::Reply>(record.steps[5].input);
		CHECK(answer.decision == execution::Decision::Kind::CARD_SELECTION);
		CHECK(answer.indices == std::vector<std::size_t>{1});
		CHECK(record.steps.back().check.hash == session.hash());
	}

	const auto replay = flow::MatchReplay::run(41, cards, record).value();
	CHECK(replay->hash() == record.steps.back().check.hash);

	auto wrong_kind = record;
	std::get<flow::MatchRecord::Reply>(wrong_kind.steps[4].input).decision = execution::Decision::Kind::MONSTER_LOCATION;
	const auto mismatch = flow::MatchReplay::run(42, cards, wrong_kind);
	REQUIRE_FALSE(mismatch.has_value());
	CHECK(mismatch.error().step == 4);
	CHECK(mismatch.error().reason == flow::MatchReplay::Mismatch::INPUT);

	record.steps[3].input = invalid;
	const auto changed = flow::MatchReplay::run(42, cards, record);
	REQUIRE_FALSE(changed.has_value());
	CHECK(changed.error().step == 3);
	CHECK(changed.error().reason == flow::MatchReplay::Mismatch::INPUT);
}

TEST_CASE("flow::MatchReplay 手牌魔法仅剩第三列时等待落点答复,满场时拒绝发动")
{
	using Column = domain::FieldColumn;
	using Location = flow::DecisionRequest::SpellTrapLocationDecision;
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode spell{70500004};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell}).value();
	flow::DuelConfig config{};
	config.hand_size = 6;
	for (auto& deck: config.decks)
	{
		deck.assign(10, spell);
	}

	flow::MatchRecord record;
	flow::DuelSession session{50, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	for (int i = 0; i < 2; ++i)
	{
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
	}
	const auto hand = session.snapshot()->state.player_boards[0].selection_order;
	const auto set = [&](const flow::Handle card, const Column column)
	{
		const domain::SpellTrapPlacement placement{column, domain::Position::FACE_DOWN_DEFENSE};
		REQUIRE(checked_status(session.start(flow::SetSpellTrapAction{card, placement})) == Status::IDLE);
	};
	set(hand.at(0), Column::C1);
	set(hand.at(1), Column::C2);
	set(hand.at(2), Column::C4);
	set(hand.at(3), Column::C5);
	const flow::ActivateAction activate{hand.at(5), {.code = spell, .index = 0}};
	SUBCASE("盖满后手牌没有落点,已盖卡仍在原位发动")
	{
		set(hand.at(4), Column::C3);
		const auto rejected = session.start(activate);
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::ZONE_OCCUPIED);
		CHECK_FALSE(session.pending().has_value());
		REQUIRE(checked_status(session.start(flow::ActivateAction{hand.at(4), activate.effect})) == Status::IDLE);
		CHECK(record.steps.size() == 9);
	}
	SUBCASE("确认前保持手牌,记录候选下标0而非列号")
	{
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		const auto before = session.hash();
		REQUIRE(checked_status(session.start(activate)) == Status::WAITING);
		const auto prompt = session.pending().value();
		const auto& location = std::get<Location>(prompt.payload);
		CHECK(location.card == activate.card);
		CHECK(location.candidates == Location::candidates_type{domain::SpellTrapLocation{Column::C3}});
		CHECK_FALSE(session.reply(player, prompt.id, {}).has_value());
		CHECK_FALSE(session.reply(player, prompt.id, {2}).has_value());
		CHECK(session.hash() == before);
		REQUIRE(record.steps.size() == 8);
		const auto waiting = flow::MatchReplay::run(51, cards, record).value();
		CHECK(std::get<Location>(waiting->pending()->payload).candidates == location.candidates);
		REQUIRE(checked_status(session.reply(player, prompt.id, {0})) == Status::IDLE);
		REQUIRE(record.steps.size() == 9);
		const auto& answer = std::get<flow::MatchRecord::Reply>(record.steps.back().input);
		CHECK(answer.decision == execution::Decision::Kind::SPELL_TRAP_LOCATION);
		CHECK(answer.indices == flow::DuelSession::indices_type{0});
		CHECK(flow::MatchReplay::run(52, cards, record, &checkpoint).value()->hash() == session.hash());
	}
	CHECK(flow::MatchReplay::run(53, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::MatchReplay C2 追加通常召唤仅剩第五列时等待选位,满场时跳过选卡和选位")
{
	using Column = domain::FieldColumn;
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	using Location = flow::DecisionRequest::MonsterLocationDecision;
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode spell{70500013};
	constexpr domain::CardCode monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell, monster}).value();
	flow::DuelConfig config{};
	config.hand_size = 7;
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}

	flow::MatchRecord record;
	flow::DuelSession session{54, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	REQUIRE(hand.size() == 7);
	setup.state.cards.at(hand.back()).code = spell;
	bool full = false;
	SUBCASE("仅剩第五列") {}
	SUBCASE("满场但仍有可供脚本筛选的手牌怪兽")
	{
		full = true;
	}
	for (std::size_t index = 0; index < (full ? 5uz : 4uz); ++index)
	{
		setup.state.cards.at(hand[index]).placement = domain::MonsterPlacement{domain::field_columns[index], domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::ActivateAction{hand.back(), {.code = spell, .index = 0}})) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(session)) == (full ? Status::IDLE : Status::WAITING));
	if (!full)
	{
		const auto pick = session.pending().value();
		const auto& candidates = std::get<Selection>(pick.payload).candidates;
		REQUIRE(candidates.size() == 2);
		REQUIRE(checked_status(session.reply(player, pick.id, {1})) == Status::WAITING);
		const auto prompt = session.pending().value();
		const auto& location = std::get<Location>(prompt.payload);
		CHECK(location.card == candidates.back());
		CHECK(location.candidates == Location::candidates_type{domain::MonsterLocation{Column::C5}});
		const auto steps = record.steps.size();
		CHECK_FALSE(session.reply(player, pick.id, {0}).has_value());
		CHECK_FALSE(session.reply(player, prompt.id, {}).has_value());
		CHECK_FALSE(session.reply(player, prompt.id, {4}).has_value());
		CHECK(record.steps.size() == steps);
		const auto waiting = flow::MatchReplay::run(55, cards, record).value();
		const auto restored = waiting->pending().value();
		CHECK(std::get<Location>(restored.payload).card == location.card);
		CHECK(std::get<Location>(restored.payload).candidates == location.candidates);
		REQUIRE(checked_status(session.reply(player, prompt.id, {0})) == Status::IDLE);
		CHECK_FALSE(session.reply(player, prompt.id, {0}).has_value());
		const auto& answer = std::get<flow::MatchRecord::Reply>(record.steps.back().input);
		CHECK(answer.decision == execution::Decision::Kind::MONSTER_LOCATION);
		CHECK(answer.indices == flow::DuelSession::indices_type{0});
		const auto snapshot = session.snapshot().value();
		CHECK(std::get<domain::MonsterPlacement>(snapshot.state.cards.at(location.card).placement).column == Column::C5);
	}
	CHECK(flow::MatchReplay::run(56, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::MatchReplay 后手从主要阶段1直接进入结束阶段,重放校验所选目的地")
{
	constexpr domain::CardCode monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}

	flow::MatchRecord record;
	flow::DuelSession session{45, cards, config, record};
	flow::PlayerSession viewer{session, domain::Player::SECOND};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	for (int i = 0; i < 6; ++i)
	{
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
	}
	REQUIRE(viewer.view().value().phase == domain::Phase::MAIN_1);
	const auto options = viewer.expand(Action::ADVANCE_PHASE).value().value();
	REQUIRE(options.candidates.size() == 2);
	CHECK(std::get<View::AdvancePhase>(options.candidates[0]).destination == domain::Phase::BATTLE);
	CHECK(std::get<View::AdvancePhase>(options.candidates[1]).destination == domain::Phase::END);

	const flow::CatalogActionPayload invalid{flow::AdvancePhaseAction{domain::Phase::MAIN_2}};
	CHECK_FALSE(session.start(invalid).has_value());
	CHECK_FALSE(viewer.start(options.id, 2).has_value());
	CHECK(viewer.expand(Action::ADVANCE_PHASE).value().value() == options);
	CHECK(record.steps.size() == 7);

	REQUIRE(checked_status(viewer.start(options.id, 1)) == Status::IDLE);
	CHECK(viewer.view().value().phase == domain::Phase::END);
	CHECK_FALSE(viewer.start(options.id, 0).has_value());
	REQUIRE(record.steps.size() == 8);
	auto& input = std::get<flow::CatalogActionPayload>(record.steps.back().input);
	CHECK(std::get<flow::AdvancePhaseAction>(input).destination == domain::Phase::END);
	CHECK(flow::MatchReplay::run(46, cards, record).value()->hash() == session.hash());

	// 旧记录中的无参推进仍沿用默认路径
	record.steps[1].input = flow::CatalogActionPayload{flow::AdvancePhaseAction{}};
	CHECK(flow::MatchReplay::run(46, cards, record).value()->hash() == session.hash());

	input = flow::AdvancePhaseAction{domain::Phase::BATTLE};
	const auto changed = flow::MatchReplay::run(47, cards, record);
	REQUIRE_FALSE(changed.has_value());
	CHECK(changed.error().reason == flow::MatchReplay::Mismatch::STATE);
	CHECK(changed.error().step == 7);
}

TEST_CASE("flow::MatchReplay 合法发动后结算失败仍返回实际状态并写入记录")
{
	constexpr domain::CardCode broken{70500049};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{broken}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, broken);
	}

	flow::MatchRecord record;
	flow::DuelSession session{43, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	for (int i = 0; i < 2; ++i)
	{
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
	}

	const auto activate = session.expand(Action::ACTIVATE).value().front().action;
	REQUIRE(checked_status(session.start(activate)) == Status::WAITING);
	const auto result = test::place_hand_spell(session);
	REQUIRE(result.has_value());
	CHECK(result->status == Status::IDLE);
	CHECK(session.current_status() == result->status);
	REQUIRE(result->execution_error.has_value());
	CHECK(result->execution_error->reason == domain::RejectReason::RESOLUTION_FAILED);
	REQUIRE(record.steps.size() == 5);
	CHECK(record.steps.back().check.error == result->execution_error->reason);
	CHECK(record.steps.back().check.status == result->status);
	CHECK(flow::MatchReplay::run(44, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::MatchReplay 龙之灵庙记录权威下标,重放后送墓同一实例")
{
	constexpr domain::CardCode shrine{41620959}, dragon{89631139}, alternative{38517737};
	constexpr auto player = domain::Player::FIRST;
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon, alternative}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, dragon);
	}
	flow::DuelSession baseline{30, cards, config};
	REQUIRE(checked_status(baseline.initialize()) == Status::IDLE);
	auto setup = baseline.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto& board = setup.state.player_boards[0];
	setup.state.cards.at(board.selection_order.front()).code = shrine;
	const auto selected = board.deck_zones.at(2);
	setup.state.cards.at(selected).code = alternative;
	flow::MatchRecord record;
	{
		flow::DuelSession match{31, cards, config, record};
		REQUIRE(match.restore(setup).has_value());
		flow::PlayerSession participant{match, player};
		const auto activate = participant.expand(Action::ACTIVATE).value().value();
		REQUIRE(checked_status(participant.start(activate.id, 0)) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(match)) == Status::WAITING);
		const auto prompt = participant.pending().value().value();
		const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
		REQUIRE(std::get<flow::PlayerDecisionView::DeckCard>(selection.candidates.front()).code == alternative);
		REQUIRE(checked_status(participant.reply(prompt.id, {0})) == Status::IDLE);
	}
	REQUIRE(record.steps.size() == 4);
	const auto& answer = std::get<flow::MatchRecord::Reply>(record.steps.back().input);
	CHECK(answer.indices == std::vector<std::size_t>{2});
	const auto replay = flow::MatchReplay::run(32, cards, record).value();
	CHECK(domain::zone_of(replay->snapshot().value().state.cards.at(selected).placement) == domain::Zone::GRAVEYARD);
	auto previous = record;
	previous.version = flow::MatchRecord::current_version - 1;
	const auto incompatible = flow::MatchReplay::run(34, cards, previous);
	REQUIRE_FALSE(incompatible.has_value());
	CHECK(incompatible.error().reason == flow::MatchReplay::Mismatch::VERSION);
	CHECK_FALSE(incompatible.error().step.has_value());
	std::get<flow::MatchRecord::Reply>(record.steps.back().input).indices = {0};
	const auto changed = flow::MatchReplay::run(33, cards, record);
	REQUIRE_FALSE(changed.has_value());
	CHECK(changed.error().step == 3);
	CHECK(changed.error().reason == flow::MatchReplay::Mismatch::STATUS);
}

TEST_CASE("flow::MatchReplay 巨大老鼠互相战破,重放到第二席选发后由第一席继续应答")
{
	using Request = flow::DecisionRequest;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode rat{97017120};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{rat}).value();
	flow::DuelConfig config{};
	config.seed = 42;
	for (auto& deck: config.decks)
	{
		deck.assign(10, rat);
	}

	flow::MatchRecord record;
	flow::DuelSession live{45, cards, config, record};
	REQUIRE(checked_status(live.initialize()) == Status::IDLE);
	const auto play = [&](const Action action) -> Status
	{
		const auto entries = live.expand(action).value();
		const auto choice = std::ranges::find(entries, true, &flow::CatalogEntry::available);
		REQUIRE(choice != entries.end());
		return checked_status(live.start(choice->action));
	};

	for (const auto player: {first, second})
	{
		REQUIRE(play(Action::ADVANCE_PHASE) == Status::IDLE);
		REQUIRE(play(Action::ADVANCE_PHASE) == Status::IDLE);
		REQUIRE(play(Action::NORMAL_SUMMON) == Status::IDLE);
		REQUIRE(play(Action::ADVANCE_PHASE) == Status::IDLE);
		if (player == first)
		{
			REQUIRE(play(Action::ADVANCE_PHASE) == Status::IDLE);
		}
	}
	REQUIRE(play(Action::DECLARE_ATTACK) == Status::WAITING);

	const auto trigger = [](const flow::DuelSession& session, const domain::Player player) -> std::pair<flow::DecisionId, flow::Handle>
	{
		const auto request = session.pending().value();
		REQUIRE(request.player == player);
		const auto& order = std::get<Request::TriggerOrderDecision>(request.payload);
		REQUIRE(order.optional);
		REQUIRE(order.candidates.size() == 1);
		const auto& choice = order.candidates.front();
		CHECK(choice.event == dsl::TriggerSource{domain::EventCode::BATTLE_DESTROYED});
		CHECK(choice.cards == std::vector{choice.source});
		return {request.id, choice.source};
	};

	// 回合玩家先选发,重放停在对方尚未决定的同一时点,原局答复不能跨局使用
	const auto [attack, attacker] = trigger(live, second);
	REQUIRE(checked_status(live.reply(second, attack, {0})) == Status::WAITING);
	const auto [defend, defender] = trigger(live, first);
	CHECK(attacker != defender);
	const auto replay = flow::MatchReplay::run(46, cards, record).value();
	const auto [restored, source] = trigger(*replay, first);
	CHECK(source == defender);
	CHECK(restored.session != defend.session);
	CHECK_FALSE(replay->reply(first, defend, {0}).has_value());
	REQUIRE(replay->pending().value().id == restored);
	CHECK(replay->hash() == live.hash());

	// 后入链的第一席先选卡,相同卡密的实例要能在重放后落到同一格
	const auto resolve = [&](flow::DuelSession& session, const flow::DecisionId id) -> flow::handles_type
	{
		flow::handles_type summoned;
		REQUIRE(checked_status(session.reply(first, id, {0})) == Status::WAITING);
		for (const auto player: {first, second})
		{
			const auto selection = session.pending().value();
			REQUIRE(selection.player == player);
			const auto& choices = std::get<Request::CardSelectionDecision>(selection.payload).candidates;
			REQUIRE(choices.size() > 1);
			REQUIRE(checked_status(session.reply(player, selection.id, {1})) == Status::WAITING);

			const auto placement = session.pending().value();
			REQUIRE(placement.player == player);
			const auto& location = std::get<Request::MonsterLocationDecision>(placement.payload);
			CHECK(location.card == choices[1]);
			REQUIRE(location.candidates.at(0).column == domain::FieldColumn::C1);
			summoned.push_back(location.card);
			REQUIRE(checked_status(session.reply(player, placement.id, {0})) == (player == first ? Status::WAITING : Status::IDLE));
		}
		const auto snapshot = session.snapshot().value();
		for (const auto card: summoned)
		{
			const auto& monster = std::get<domain::MonsterPlacement>(snapshot.state.cards.at(card).placement);
			CHECK(monster.column == domain::FieldColumn::C1);
			CHECK(monster.position == domain::Position::FACE_UP_ATTACK);
		}
		return summoned;
	};
	const auto summoned = resolve(live, defend);
	// 两个链环各自完成洗牌,选卡与落点答复之间不消耗随机源
	const auto& steps = record.steps;
	REQUIRE(steps.size() >= 5);
	const auto before = steps.size() - 5;
	CHECK(steps[before].check.random_hash == steps[before + 1].check.random_hash);
	CHECK(steps[before + 1].check.random_hash != steps[before + 2].check.random_hash);
	CHECK(steps[before + 2].check.random_hash == steps[before + 3].check.random_hash);
	CHECK(steps[before + 3].check.random_hash != steps[before + 4].check.random_hash);
	const auto resumed = resolve(*replay, restored);
	CHECK(resumed == summoned);
	CHECK(replay->hash() == live.hash());
	CHECK(flow::MatchReplay::run(47, cards, record).value()->hash() == live.hash());
}

TEST_CASE("flow::Match 主动操作按局与空闲轮次校验,拒绝非法输入并保留当前决策")
{
	constexpr domain::CardCode spell{70500072};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, spell);
	}
	flow::DuelSession session{3, cards, config};
	flow::PlayerSession owner{session, domain::Player::FIRST};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	CHECK(owner.expand(Action::ACTIVATE).error().reason == domain::RejectReason::NOT_INITIALIZED);
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	const auto advance = owner.expand(Action::ADVANCE_PHASE).value().value();
	CHECK_FALSE(owner.expand(Action::ACTIVATE).value().has_value());
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}})) == Status::IDLE);
	CHECK_FALSE(owner.start(advance.id, 0).has_value());
	const auto next = owner.expand(Action::ADVANCE_PHASE).value().value();
	REQUIRE(checked_status(owner.start(next.id, 0)) == Status::IDLE);
	const auto snapshot = session.snapshot().value();
	const auto before = owner.expand(Action::ACTIVATE).value().value();
	REQUIRE(session.restore(snapshot).has_value());
	owner.reset();
	const auto current = owner.expand(Action::ACTIVATE).value().value();
	CHECK(current.id != before.id);
	CHECK(current.candidates == before.candidates);
	const auto hash = session.hash();
	auto foreign = current.id;
	++foreign.session;
	CHECK_FALSE(owner.start(foreign, 0).has_value());
	CHECK_FALSE(owner.start(before.id, 0).has_value());
	CHECK_FALSE(opponent.start(current.id, 0).has_value());
	CHECK_FALSE(owner.start(current.id, current.candidates.size()).has_value());
	CHECK(session.hash() == hash);
	CHECK(owner.expand(Action::ACTIVATE).value().value() == current);
	REQUIRE(checked_status(owner.start(current.id, 0)) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
	const auto prompt = owner.pending().value().value();
	CHECK_FALSE(owner.expand(Action::ADVANCE_PHASE).has_value());
	CHECK_FALSE(owner.start(current.id, 0).has_value());
	CHECK(owner.pending().value().value().id == prompt.id);
	REQUIRE(checked_status(owner.reply(prompt.id, {0})) == Status::IDLE);
	CHECK_FALSE(owner.start(current.id, 0).has_value());
	CHECK(owner.expand(Action::ACTIVATE).value().value().id != current.id);
}

TEST_CASE("flow::Match 玩家主动候选按手牌与场上位置提交,隐藏对手里侧身份")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode monster{70500001}, tribute{70500006}, spell{70500004};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, tribute, spell}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}
	flow::DuelSession session{4, cards, config};
	flow::PlayerSession participant{session, first};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	std::vector<flow::Handle> hand;
	std::vector<flow::Handle> other;
	for (const auto& [handle, card]: setup.state.cards)
	{
		if (domain::zone_of(card.placement) == domain::Zone::HAND)
		{
			(card.owner == first ? hand : other).push_back(handle);
		}
	}
	REQUIRE(hand.size() == 5);
	REQUIRE_FALSE(other.empty());
	setup.state.cards.at(hand[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	setup.state.cards.at(hand[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	setup.state.cards.at(hand[2]).code = tribute;
	setup.state.cards.at(hand[3]).code = spell;
	setup.state.cards.at(other.front()).placement = domain::MonsterPlacement{Column::C4, Position::FACE_DOWN_DEFENSE};
	REQUIRE(session.restore(setup).has_value());
	const auto initial = participant.view().value();
	const auto zone = std::ranges::find_if(initial.zones,
	                                       [](const flow::PlayerView::Zone& pile) noexcept -> bool
	                                       {
		                                       return pile.player == first && pile.zone == domain::Zone::HAND;
	                                       });
	REQUIRE(zone != initial.zones.end());
	const auto submit = [&](const View& view, const std::size_t index)
	{
		REQUIRE(checked_status(participant.start(view.id, index)) == Status::IDLE);
		return session.snapshot().value();
	};

	SUBCASE("盖放魔法卡,提交末项")
	{
		const auto view = participant.expand(Action::SET_SPELL_TRAP).value().value();
		REQUIRE(view.candidates.size() == 5);
		const auto& set = std::get<View::SetSpellTrap>(view.candidates.back());
		CHECK(zone->cards.at(set.card.index.value()).code == spell);
		CHECK(std::get<domain::SpellTrapPlacement>(set.placement).column == Column::C5);
		const auto final = submit(view, view.candidates.size() - 1);
		CHECK(final.state.cards.at(hand[3]).placement == set.placement);
	}

	SUBCASE("上级盖放,两只祭品包含里侧怪兽")
	{
		const auto view = participant.expand(Action::SET_SUMMON).value().value();
		const auto found = std::ranges::find_if(view.candidates,
		                                        [](const View::Candidate& candidate) noexcept -> bool
		                                        {
			                                        const auto& summon = std::get<View::Summon>(candidate);
			                                        return summon.tributes.size() == 2 && summon.column == Column::C5;
		                                        });
		REQUIRE(found != view.candidates.end());
		const auto& summon = std::get<View::Summon>(*found);
		CHECK(zone->cards.at(summon.card.index.value()).code == tribute);
		CHECK(std::ranges::contains(summon.tributes, Column::C1, &flow::CardLocation::column));
		CHECK(std::ranges::contains(summon.tributes, Column::C2, &flow::CardLocation::column));
		const auto final = submit(view, static_cast<std::size_t>(found - view.candidates.begin()));
		CHECK(domain::zone_of(final.state.cards.at(hand[0]).placement) == domain::Zone::GRAVEYARD);
		CHECK(domain::zone_of(final.state.cards.at(hand[1]).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.cards.at(hand[2]).placement == domain::Placement{domain::MonsterPlacement{Column::C5, Position::FACE_DOWN_DEFENSE}});
	}

	SUBCASE("过滤不可用项后反转召唤和改变表示形式")
	{
		const auto flip = participant.expand(Action::FLIP_SUMMON).value().value();
		const auto change = participant.expand(Action::CHANGE_POSITION).value().value();
		REQUIRE(flip.candidates.size() == 1);
		CHECK(std::get<View::FlipSummon>(flip.candidates.front()).card.column == Column::C2);
		REQUIRE(change.candidates.size() == 1);
		const auto& choice = std::get<View::ChangePosition>(change.candidates.front());
		CHECK(choice.card.column == Column::C1);
		CHECK(choice.position == Position::FACE_UP_DEFENSE);
		const auto changed = submit(change, 0);
		CHECK(std::get<domain::MonsterPlacement>(changed.state.cards.at(hand[0]).placement).position == choice.position);
		CHECK_FALSE(participant.start(flip.id, 0).has_value());
		const auto flipped = submit(participant.expand(Action::FLIP_SUMMON).value().value(), 0);
		CHECK(std::get<domain::MonsterPlacement>(flipped.state.cards.at(hand[1]).placement).position == Position::FACE_UP_ATTACK);
	}

	SUBCASE("替换里侧目标身份后可见攻击候选相同")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
		REQUIRE(session.restore(setup).has_value());
		participant.reset();
		const auto original = participant.expand(Action::DECLARE_ATTACK).value().value();
		setup.state.cards.at(other.front()).code = tribute;
		REQUIRE(session.restore(setup).has_value());
		participant.reset();
		const auto view = participant.expand(Action::DECLARE_ATTACK).value().value();
		CHECK(view.candidates == original.candidates);
		REQUIRE(view.candidates.size() == 1);
		const auto& attack = std::get<View::DeclareAttack>(view.candidates.front());
		CHECK(attack.attacker.column == Column::C1);
		REQUIRE(attack.target.has_value());
		CHECK(attack.target->player == second);
		CHECK(attack.target->column == Column::C4);
		CHECK_FALSE(attack.target->index.has_value());
		const auto final = submit(view, 0);
		CHECK(final.state.player_boards[0].life_points == config.life_points - 1000);
	}
}
