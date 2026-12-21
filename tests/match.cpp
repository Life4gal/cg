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
	using Status = flow::SessionStatus;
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

TEST_CASE("flow::MatchReplay C2 主要阶段2两张魍魉跋扈连锁,后发的陷阱用掉唯一候选")
{
	using Request = flow::DecisionRequest;
	using Column = domain::FieldColumn;
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode trap{75025112}, rat{97017120};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trap, rat}).value();
	flow::DuelConfig config{};
	config.hand_size = 3;
	for (auto& deck: config.decks)
	{
		deck.assign(6, rat);
	}
	flow::MatchRecord record;
	flow::DuelSession duel{83, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	const auto& hand = setup.state.player_boards[0].selection_order;
	for (const auto [index, column]: std::array{Column::C1, Column::C2} | std::views::enumerate)
	{
		auto& card = setup.state.cards.at(hand[index]);
		card.code = trap;
		card.placement = domain::SpellTrapPlacement{column, domain::Position::FACE_DOWN_DEFENSE};
	}
	const flow::ActivateAction activate{hand[0], {.code = trap, .index = 0}};
	setup.phase = domain::Phase::BATTLE;
	REQUIRE(duel.restore(setup).has_value());
	const auto rejected = duel.start(activate);
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::WRONG_PHASE);

	setup.phase = domain::Phase::MAIN_2;
	REQUIRE(duel.restore(setup).has_value());
	REQUIRE(checked_status(duel.start(activate)) == Status::WAITING);
	CHECK(std::get<Request::ChainResponseDecision>(duel.pending()->payload).candidates.at(0).source == hand[1]);
	REQUIRE(checked_status(duel.reply(player, duel.pending()->id, {0})) == Status::WAITING);
	CHECK(std::get<Request::CardSelectionDecision>(duel.pending()->payload).candidates == flow::handles_type{hand[2]});
	REQUIRE(checked_status(duel.reply(player, duel.pending()->id, {0})) == Status::WAITING);
	CHECK(std::holds_alternative<Request::MonsterPositionDecision>(duel.pending()->payload));
	REQUIRE(checked_status(duel.reply(player, duel.pending()->id, {0})) == Status::WAITING);
	CHECK(std::holds_alternative<Request::MonsterLocationDecision>(duel.pending()->payload));
	REQUIRE(checked_status(duel.reply(player, duel.pending()->id, {0})) == Status::IDLE);
	const auto result = duel.snapshot().value();
	CHECK(domain::zone_of(result.state.cards.at(hand[2]).placement) == domain::Zone::MONSTER);
	CHECK(domain::zone_of(result.state.cards.at(hand[0]).placement) == domain::Zone::GRAVEYARD);
	CHECK(domain::zone_of(result.state.cards.at(hand[1]).placement) == domain::Zone::GRAVEYARD);
	CHECK(flow::MatchReplay::run(84, cards, record).value()->hash() == duel.hash());
}

TEST_CASE("flow::DuelSession 主动召唤与盖放逐项校验,拒绝后保留操作轮次和权威记录")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Reason = domain::RejectReason;
	constexpr auto player = domain::Player::SECOND;
	constexpr domain::CardCode low{70500001}, high{70500006}, permission{70500009}, spell{70500004}, alternative{38517737};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{low, high, permission, spell, alternative}).value();
	flow::DuelConfig config{};
	config.first = player;
	config.hand_size = 9;
	for (auto& deck: config.decks)
	{
		deck.assign(12, low);
	}
	flow::MatchRecord record;
	flow::DuelSession session{90, cards, config, record};
	flow::PlayerSession viewer{session, player};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	const auto& hand = setup.state.player_boards[1].selection_order;
	const auto& other = setup.state.player_boards[0].selection_order;
	const auto phase = session.start(flow::NormalSummonAction{hand[5], Column::C3, {}});
	REQUIRE_FALSE(phase.has_value());
	CHECK(phase.error().reason == Reason::WRONG_PHASE);
	setup.phase = domain::Phase::MAIN_2;
	auto& instances = setup.state.cards;
	instances.at(hand[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	instances.at(hand[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	instances.at(hand[1]).owner = domain::Player::FIRST;
	instances.at(hand[2]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(hand[3]).code = high;
	instances.at(hand[4]).code = permission;
	instances.at(hand[6]).placement = domain::GraveyardPlacement{};
	instances.at(hand[7]).code = spell;
	instances.at(hand[8]).code = alternative;
	instances.at(other[0]).owner = player;
	instances.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	REQUIRE(session.restore(setup).has_value());

	SUBCASE("两种表示的全部目录项与单项入口一致")
	{
		for (const auto kind: {Action::NORMAL_SUMMON, Action::SET_SUMMON})
		{
			const auto entries = session.expand(kind).value();
			REQUIRE(entries.size() == (1 + 3 + 6 + 3) * domain::total_field_columns);
			// 低星3个空位,普通上级5+4+4,放宽来源后再多4+4+3,特召怪兽无合法项
			CHECK(std::ranges::count(entries, true, &flow::CatalogEntry::available) == 3 + 13 + 24);
			flow::DuelSession trial{91, cards, config};
			for (const auto& entry: entries)
			{
				REQUIRE(trial.restore(setup).has_value());
				const auto result = trial.start(entry.action);
				REQUIRE(result.has_value() == entry.available);
				if (result)
				{
					CHECK(checked_status(result) == Status::IDLE);
				}
				else
				{
					CHECK(result.error().reason == entry.reason);
				}
			}
		}
		return;
	}

	const auto options = viewer.expand(Action::SET_SUMMON).value().value();
	const auto before = session.hash();
	const auto reject = [&](const flow::CatalogActionPayload& action, const Reason reason = Reason::INVALID_TARGET)
	{
		const auto result = session.start(action);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == reason);
	};
	reject(flow::NormalSummonAction{{}, Column::C3, {}});
	reject(flow::NormalSummonAction{other[1], Column::C3, {}}, Reason::NOT_YOUR_TURN);
	reject(flow::SetSummonAction{hand[0], Column::C3, {}});
	reject(flow::SetSummonAction{hand[7], Column::C3, {}});
	reject(flow::NormalSummonAction{hand[5], static_cast<Column>(5), {}});
	reject(flow::NormalSummonAction{hand[5], Column::C3, {hand[0]}});
	reject(flow::SetSummonAction{hand[3], Column::C3, {hand[0]}});
	reject(flow::SetSummonAction{hand[3], Column::C3, {hand[1], hand[0]}});
	for (const auto invalid: {flow::Handle{}, hand[0], hand[3], hand[5], hand[6], other[0], other[1]})
	{
		reject(flow::NormalSummonAction{hand[3], Column::C3, {hand[0], invalid}});
	}
	// 对方第1列及共享额外怪兽区均不能腾出己方同列
	for (const auto column: {Column::C1, Column::C2})
	{
		reject(flow::SetSummonAction{hand[4], column, {hand[2], other[0]}}, Reason::ZONE_OCCUPIED);
	}
	CHECK(session.hash() == before);
	CHECK(viewer.expand(Action::SET_SUMMON).value().value() == options);
	REQUIRE(record.steps.size() == 2);

	SUBCASE("原轮次可继续按本席下标提交,恢复后旧下标失效")
	{
		REQUIRE(checked_status(viewer.start(options.id, std::size_t{0})) == Status::IDLE);
		CHECK_FALSE(viewer.start(options.id, std::size_t{0}).has_value());
		REQUIRE(session.restore(setup).has_value());
		CHECK_FALSE(viewer.start(options.id, std::size_t{0}).has_value());
		CHECK(session.hash() == before);
	}
	SUBCASE("直接提交混合祭品,重复输入被拒绝")
	{
		const flow::NormalSummonAction action{hand[4], Column::C2, {hand[1], other[0]}};
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		reject(action, Reason::ALREADY_PERFORMED);
		const auto result = session.snapshot().value();
		CHECK(result.state.cards.at(hand[4]).summon_record.materials == action.tributes);
		CHECK(result.state.cards.at(hand[4]).placement == domain::Placement{domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK}});
	}
	const flow::MatchReplay::Checkpoint checkpoint{.step = 1, .snapshot = setup};
	CHECK(flow::MatchReplay::run(92, cards, record).value()->hash() == session.hash());
	CHECK(flow::MatchReplay::run(93, cards, record, &checkpoint).value()->hash() == session.hash());
	record.steps.at(2).input = flow::CatalogActionPayload{flow::SetSummonAction{hand[3], Column::C1, {hand[0], hand[0]}}};
	const auto mismatch = flow::MatchReplay::run(94, cards, record);
	REQUIRE_FALSE(mismatch.has_value());
	CHECK(mismatch.error().reason == flow::MatchReplay::Mismatch::INPUT);
	CHECK(mismatch.error().step == 2);
}

TEST_CASE("flow::DuelSession C2 满场时按解放后的可用列筛选通常召唤手续")
{
	using Request = flow::DecisionRequest;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	constexpr auto first = domain::Player::FIRST;
	constexpr domain::CardCode trap{75025112}, dragon{89631139}, rat{97017120}, alternative{38517737}, cyber{70095154}, permission{70500009};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trap, dragon, rat, alternative, cyber, permission}).value();
	flow::DuelConfig config{};
	config.hand_size = 8;
	for (auto& deck: config.decks)
	{
		deck.assign(10, rat);
	}
	flow::DuelSession duel{85, cards, config};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	const auto summon = hand.at(5);
	const auto source = hand.at(6);
	for (const auto [index, column]: domain::field_columns | std::views::enumerate)
	{
		setup.state.cards.at(hand.at(index)).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
	}
	setup.state.cards.at(source).code = trap;
	setup.state.cards.at(source).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	const flow::ActivateAction activate{source, {.code = trap, .index = 0}};
	SUBCASE("满场仅有低星和特殊召唤怪兽时不可发动")
	{
		setup.state.cards.at(summon).code = alternative;
		REQUIRE(duel.restore(setup).has_value());
		CHECK_FALSE(duel.start(activate).has_value());
		CHECK_FALSE(duel.pending().has_value());
	}
	SUBCASE("主动上级召唤也可复用解放的列,其余占用列仍拒绝")
	{
		setup.state.cards.at(summon).code = dragon;
		REQUIRE(duel.restore(setup).has_value());
		flow::NormalSummonAction action{summon, Column::C3, {hand[1], hand[4]}};
		const auto rejected = duel.start(action);
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::ZONE_OCCUPIED);
		action.column = Column::C5;
		// 本次召唤成功后场上已腾出一格,陷阱可以召唤手牌中的老鼠
		REQUIRE(checked_status(duel.start(action)) == Status::WAITING);
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {})) == Status::IDLE);
		const auto result = duel.snapshot().value();
		CHECK(result.normal_summoned);
		CHECK(result.state.cards.at(summon).summon_record.materials == action.tributes);
		CHECK(std::get<domain::MonsterPlacement>(result.state.cards.at(summon).placement).column == Column::C5);
	}
	SUBCASE("效果召唤只腾出一列也要选位")
	{
		const auto& other = setup.state.player_boards[1].selection_order;
		flow::handles_type released{};
		SUBCASE("电子龙只需解放一只")
		{
			setup.state.cards.at(summon).code = cyber;
		}
		SUBCASE("额外许可允许解放对方怪兽,第一只选对方后第二只只能选自己")
		{
			setup.state.cards.at(summon).code = permission;
			setup.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
			setup.state.cards.at(other[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
			released.push_back(other[0]);
		}
		REQUIRE(duel.restore(setup).has_value());
		REQUIRE(checked_status(duel.start(activate)) == Status::WAITING);
		CHECK(std::get<Request::CardSelectionDecision>(duel.pending()->payload).candidates == flow::handles_type{summon});
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {0})) == Status::WAITING);
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {0})) == Status::WAITING);
		if (!released.empty())
		{
			const auto pick = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
			CHECK(pick.max == 1);
			REQUIRE(pick.candidates.at(5) == other[0]);
			CHECK_FALSE(duel.reply(first, duel.pending()->id, {5, 6}).has_value());
			REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {5})) == Status::WAITING);
		}
		const auto pick = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
		CHECK(pick.min == 1);
		CHECK(pick.max == 1);
		REQUIRE(pick.candidates == flow::handles_type(hand.begin(), hand.begin() + 5));
		released.push_back(hand[3]);
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {3})) == Status::WAITING);
		const auto location = std::get<Request::MonsterLocationDecision>(duel.pending()->payload);
		CHECK(location.candidates == Request::MonsterLocationDecision::candidates_type{{Column::C4}});
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {0})) == Status::IDLE);
		const auto result = duel.snapshot().value();
		CHECK(result.state.cards.at(summon).summon_record.materials == released);
	}
}

TEST_CASE("flow::MatchReplay C2 魍魉跋扈满场上级召唤,逐步重放选卡、表示、解放和选位")
{
	using Request = flow::DecisionRequest;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode trap{75025112}, dragon{89631139}, rat{97017120}, judgment{41420027}, pot{55144522}, alternative{38517737};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trap, dragon, rat, judgment, pot, alternative}).value();
	flow::DuelConfig config{};
	config.hand_size = 9;
	for (auto& deck: config.decks)
	{
		deck.assign(14, rat);
	}
	flow::MatchRecord record;
	flow::DuelSession duel{80, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	const auto& other = setup.state.player_boards[1].selection_order;
	const auto summon = hand.at(5);
	const auto source = hand.at(6);
	for (const auto [index, column]: domain::field_columns | std::views::enumerate)
	{
		setup.state.cards.at(hand.at(index)).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
	}
	setup.state.cards.at(summon).code = dragon;
	setup.state.cards.at(hand.at(7)).code = alternative;
	setup.state.cards.at(source).code = trap;
	setup.state.cards.at(source).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	const flow::ActivateAction activate{source, {.code = trap, .index = 0}};
	bool chained = false;
	bool setting = false;
	bool negate = false;
	SUBCASE("已使用通常召唤次数,连锁1表侧召唤")
	{
		setup.normal_summoned = true;
	}
	SUBCASE("连锁1盖放")
	{
		setting = true;
	}
	SUBCASE("连锁1神之宣告无效召唤,已解放的两只留在墓地")
	{
		negate = true;
	}
	SUBCASE("对方回合连锁2表侧召唤")
	{
		chained = true;
	}
	SUBCASE("对方回合连锁2盖放")
	{
		chained = true;
		setting = true;
	}
	setup.turn_player = chained ? second : first;
	setup.state.cards.at(other[0]).code = judgment;
	setup.state.cards.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	setup.state.cards.at(other[1]).code = pot;
	REQUIRE(duel.restore(setup).has_value());
	if (chained)
	{
		REQUIRE(checked_status(duel.start(flow::ActivateAction{other[1], {.code = pot, .index = 0}})) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(duel)) == Status::WAITING);
		REQUIRE(duel.pending()->player == first);
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {0})) == Status::WAITING);
	}
	else
	{
		REQUIRE(checked_status(duel.start(activate)) == Status::WAITING);
	}
	// 放过陷阱卡的发动,只在允许的场景无效召唤
	const auto response = duel.pending().value();
	REQUIRE(response.player == second);
	CHECK(std::get<Request::ChainResponseDecision>(response.payload).candidates.at(0).effect.index == 1);
	REQUIRE(checked_status(duel.reply(second, response.id, {})) == Status::WAITING);

	const auto answer = [&](const flow::DuelSession::indices_type& indices) -> Status
	{
		const auto pending = duel.pending().value();
		REQUIRE(pending.player == first);
		CHECK_FALSE(duel.reply(first, pending.id, {}).has_value());
		CHECK_FALSE(duel.reply(second, pending.id, indices).has_value());
		const auto replay = flow::MatchReplay::run(81, cards, record).value();
		const auto restored = replay->pending().value();
		CHECK(restored.payload.index() == pending.payload.index());
		CHECK_FALSE(replay->reply(first, pending.id, indices).has_value());
		const auto status = checked_status(duel.reply(first, pending.id, indices));
		CHECK(checked_status(replay->reply(first, restored.id, indices)) == status);
		CHECK(replay->hash() == duel.hash());
		return status;
	};
	const auto pick = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
	CHECK(pick.min == 1);
	CHECK(pick.max == 1);
	CHECK(pick.candidates == flow::handles_type{summon});
	REQUIRE(answer({0}) == Status::WAITING);
	const auto position = std::get<Request::MonsterPositionDecision>(duel.pending()->payload);
	CHECK(position.card == summon);
	CHECK(position.candidates == std::vector{Position::FACE_UP_ATTACK, Position::FACE_DOWN_DEFENSE});
	REQUIRE(answer({setting ? 1uz : 0uz}) == Status::WAITING);
	// 连锁 1 清理完原链才选祭品,连锁 2 处理期间原魔陷仍在场
	flow::PlayerSession observer{duel, second};
	const auto field = observer.view().value().field;
	CHECK(std::ranges::any_of(field, [trap](const auto& slot) { return slot.card && slot.card->code == trap; }) == chained);
	const auto materials = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
	CHECK(materials.min == 2);
	CHECK(materials.max == 2);
	REQUIRE(materials.candidates == flow::handles_type(hand.begin(), hand.begin() + 5));
	CHECK_FALSE(duel.reply(first, duel.pending()->id, {1, 1}).has_value());
	REQUIRE(answer({1, 4}) == Status::WAITING);
	const auto location = std::get<Request::MonsterLocationDecision>(duel.pending()->payload);
	CHECK(location.card == summon);
	CHECK(location.candidates == Request::MonsterLocationDecision::candidates_type{{Column::C2}, {Column::C5}});
	const auto declaration = !chained && !setting;
	REQUIRE(answer({1}) == (declaration ? Status::WAITING : Status::IDLE));
	if (declaration)
	{
		const auto prompt = duel.pending().value();
		REQUIRE(prompt.player == second);
		CHECK(std::get<Request::ChainResponseDecision>(prompt.payload).candidates.at(0).effect.index == 0);
		flow::DuelSession::indices_type reply{};
		if (negate)
		{
			reply.push_back(0);
		}
		REQUIRE(checked_status(duel.reply(second, prompt.id, reply)) == Status::IDLE);
	}
	const auto result = duel.snapshot().value();
	CHECK(result.normal_summoned == setup.normal_summoned);
	CHECK(result.state.player_boards[1].life_points == (negate ? 4000 : 8000));
	CHECK(result.state.player_boards[1].deck_zones.size() == (chained ? 3 : 5));
	for (const auto material: {hand[1], hand[4]})
	{
		const auto& released = result.state.cards.at(material);
		CHECK(domain::zone_of(released.placement) == domain::Zone::GRAVEYARD);
		CHECK(released.move_provenance.reason.contains(domain::Reason::RELEASE));
	}
	const auto& monster = result.state.cards.at(summon);
	if (negate)
	{
		CHECK(domain::zone_of(monster.placement) == domain::Zone::GRAVEYARD);
	}
	else
	{
		const auto placed = std::get<domain::MonsterPlacement>(monster.placement);
		CHECK(placed.column == Column::C5);
		CHECK(placed.position == (setting ? Position::FACE_DOWN_DEFENSE : Position::FACE_UP_ATTACK));
	}
	if (!negate && !setting)
	{
		CHECK(monster.summon_record.method == domain::SummonMethod::TRIBUTE);
		CHECK(monster.summon_record.controller == first);
		CHECK(monster.summon_record.materials == flow::handles_type{hand[1], hand[4]});
	}
	else
	{
		CHECK(monster.summon_record.materials.empty());
	}
	CHECK(flow::MatchReplay::run(82, cards, record).value()->hash() == duel.hash());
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
	CHECK_FALSE(viewer.start(options.id, std::size_t{2}).has_value());
	CHECK(viewer.expand(Action::ADVANCE_PHASE).value().value() == options);
	CHECK(record.steps.size() == 7);

	REQUIRE(checked_status(viewer.start(options.id, std::size_t{1})) == Status::IDLE);
	CHECK(viewer.view().value().phase == domain::Phase::END);
	CHECK_FALSE(viewer.start(options.id, std::size_t{0}).has_value());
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
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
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
		REQUIRE(checked_status(participant.start(activate.id, std::size_t{0})) == Status::WAITING);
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
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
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
	CHECK_FALSE(owner.start(advance.id, std::size_t{0}).has_value());
	const auto next = owner.expand(Action::ADVANCE_PHASE).value().value();
	REQUIRE(checked_status(owner.start(next.id, std::size_t{0})) == Status::IDLE);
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
	CHECK_FALSE(owner.start(foreign, std::size_t{0}).has_value());
	CHECK_FALSE(owner.start(before.id, std::size_t{0}).has_value());
	CHECK_FALSE(opponent.start(current.id, std::size_t{0}).has_value());
	CHECK_FALSE(owner.start(current.id, current.candidates.size()).has_value());
	CHECK(session.hash() == hash);
	CHECK(owner.expand(Action::ACTIVATE).value().value() == current);
	REQUIRE(checked_status(owner.start(current.id, std::size_t{0})) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
	const auto prompt = owner.pending().value().value();
	CHECK_FALSE(owner.expand(Action::ADVANCE_PHASE).has_value());
	CHECK_FALSE(owner.start(current.id, std::size_t{0}).has_value());
	CHECK(owner.pending().value().value().id == prompt.id);
	REQUIRE(checked_status(owner.reply(prompt.id, {0})) == Status::IDLE);
	CHECK_FALSE(owner.start(current.id, std::size_t{0}).has_value());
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
		CHECK_FALSE(participant.start(flip.id, std::size_t{0}).has_value());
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
