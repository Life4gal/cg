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
	namespace action = flow::action;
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
	for (const auto phase: {domain::Phase::STANDBY, domain::Phase::MAIN_1})
	{
		REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{phase})) == Status::IDLE);
	}
	REQUIRE(restored.restore(live.snapshot().value()).has_value());
	const flow::ActivateAction action{live.snapshot()->state.player_boards[0].selection_order.front(), {card, 0}};
	REQUIRE(checked_status(live.start(action)) == Status::WAITING);
	REQUIRE(checked_status(restored.start(action)) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(live)) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(restored)) == Status::WAITING);
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	const auto original = live.pending().value();
	const auto replay = restored.pending().value();
	CHECK(std::get<Selection>(original.payload).candidates == std::get<Selection>(replay.payload).candidates);
}

TEST_CASE("flow::MatchReplay 权威会话只记录已接受的输入,非法动作保留原操作轮次")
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
	const flow::DuelAction invalid{flow::DeclareAttackAction{flow::Handle{}, std::nullopt}};
	{
		flow::DuelSession session{40, cards, config, record};
		CHECK_FALSE(session.current_status().has_value());
		CHECK_FALSE(session.start(invalid).has_value());
		CHECK(record.steps.empty());
		REQUIRE(checked_status(session.initialize()) == Status::IDLE);
		CHECK_FALSE(session.initialize().has_value());
		for (const auto phase: {domain::Phase::STANDBY, domain::Phase::MAIN_1})
		{
			REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{phase})) == Status::IDLE);
		}

		flow::PlayerSession viewer{session, player};
		const auto options = viewer.action_context().value();
		const auto rejected = session.start(invalid);
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::INVALID_TARGET);
		CHECK(viewer.action_context().value() == options);
		REQUIRE(record.steps.size() == 3);

		const flow::DuelAction activate{flow::ActivateAction{session.snapshot()->state.player_boards[0].selection_order.front(), {reveal, 0}}};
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
		CHECK(std::get<flow::DuelAction>(record.steps[3].input) == activate);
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
	for (const auto phase: {domain::Phase::STANDBY, domain::Phase::MAIN_1})
	{
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{phase})) == Status::IDLE);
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
	const auto phase = session.start(flow::NormalSummonAction{hand[5], Column::C3, {}, domain::NormalSummonType::SUMMON});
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

	SUBCASE("逐组核对本席祭品与落点搜索、权威单项校验")
	{
		const flow::CardLocation one{player, domain::Zone::MONSTER, Column::C1, {}};
		const flow::CardLocation two{player, domain::Zone::MONSTER, Column::C2, {}};
		const flow::CardLocation extra{{}, domain::Zone::EXTRA_MONSTER, Column::EX1, {}};
		const flow::CardLocation enemy{domain::Player::FIRST, domain::Zone::MONSTER, Column::C1, {}};
		const std::vector<flow::CardLocations> groups{{one, two}, {one, extra}, {two, extra}, {one, enemy}, {two, enemy}, {extra, enemy}};
		flow::DuelSession trial{91, cards, config};
		flow::PlayerSession seat{trial, player};
		for (const auto type: {domain::NormalSummonType::SUMMON, domain::NormalSummonType::SET})
		{
			std::size_t accepted = 0;
			for (const auto index: {0uz, 1uz, 2uz, 4uz})
			{
				const flow::CardLocation source{player, domain::Zone::HAND, {}, index};
				for (const auto& group: groups)
				{
					const auto materials = index == 2 ? flow::CardLocations{} : group;
					client::Session client{90, player};
					REQUIRE(client.apply({Status::IDLE, viewer.view().value(), {}, viewer.action_context()}));
					const bool selected =
							client.begin_normal_summon(source, type) &&
							std::ranges::all_of(
								materials,
								[&](const auto& card)
								{
									return client.toggle_tribute(card);
								}
							);
					for (const auto column: domain::field_columns)
					{
						REQUIRE(trial.restore(setup));
						const auto result = seat.start(seat.action_context()->id, action::NormalSummon{source, column, materials, type});
						const bool available = selected && std::ranges::contains(client.normal_summon_draft()->columns, column);
						REQUIRE(result.has_value() == available);
						if (result)
						{
							CHECK(checked_status(result) == Status::IDLE);
							++accepted;
						}
					}
					if (materials.empty())
					{
						break;
					}
				}
			}
			CHECK(accepted == 3 + 13 + 24);
		}
		return;
	}

	const auto options = viewer.action_context().value();
	const auto before = session.hash();
	const auto reject = [&](const flow::DuelAction& action, const Reason reason = Reason::INVALID_TARGET)
	{
		const auto result = session.start(action);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == reason);
	};
	reject(flow::NormalSummonAction{{}, Column::C3, {}, domain::NormalSummonType::SUMMON});
	reject(flow::NormalSummonAction{other[1], Column::C3, {}, domain::NormalSummonType::SUMMON}, Reason::NOT_YOUR_TURN);
	reject(flow::NormalSummonAction{hand[0], Column::C3, {}, domain::NormalSummonType::SET});
	reject(flow::NormalSummonAction{hand[7], Column::C3, {}, domain::NormalSummonType::SET});
	reject(flow::NormalSummonAction{hand[5], static_cast<Column>(5), {}, domain::NormalSummonType::SUMMON});
	reject(flow::NormalSummonAction{hand[5], Column::C3, {hand[0]}, domain::NormalSummonType::SUMMON});
	reject(flow::NormalSummonAction{hand[3], Column::C3, {hand[0]}, domain::NormalSummonType::SET});
	reject(flow::NormalSummonAction{hand[3], Column::C3, {hand[1], hand[0]}, domain::NormalSummonType::SET});
	for (const auto invalid: {flow::Handle{}, hand[0], hand[3], hand[5], hand[6], other[0], other[1]})
	{
		reject(flow::NormalSummonAction{hand[3], Column::C3, {hand[0], invalid}, domain::NormalSummonType::SUMMON});
	}
	// 对方第1列及共享额外怪兽区均不能腾出己方同列
	for (const auto column: {Column::C1, Column::C2})
	{
		reject(flow::NormalSummonAction{hand[4], column, {hand[2], other[0]}, domain::NormalSummonType::SET}, Reason::ZONE_OCCUPIED);
	}
	CHECK(session.hash() == before);
	CHECK(viewer.action_context().value() == options);
	REQUIRE(record.steps.size() == 2);

	SUBCASE("原轮次可继续提交完整动作,恢复后旧轮次失效")
	{
		const action::NormalSummon set{{player, domain::Zone::HAND, {}, 2}, Column::C3, {}, domain::NormalSummonType::SET};
		REQUIRE(checked_status(viewer.start(options.id, set)) == Status::IDLE);
		CHECK_FALSE(viewer.start(options.id, set).has_value());
		REQUIRE(session.restore(setup).has_value());
		CHECK_FALSE(viewer.start(options.id, set).has_value());
		CHECK(session.hash() == before);
	}
	SUBCASE("直接提交混合祭品,重复输入被拒绝")
	{
		const flow::NormalSummonAction action{hand[4], Column::C2, {hand[1], other[0]}, domain::NormalSummonType::SUMMON};
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		reject(action, Reason::ALREADY_PERFORMED);
		const auto result = session.snapshot().value();
		CHECK(result.state.cards.at(hand[4]).summon_record.materials == action.tributes);
		CHECK(result.state.cards.at(hand[4]).placement == domain::Placement{domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK}});
	}
	const flow::MatchReplay::Checkpoint checkpoint{.step = 1, .snapshot = setup};
	CHECK(flow::MatchReplay::run(92, cards, record).value()->hash() == session.hash());
	CHECK(flow::MatchReplay::run(93, cards, record, &checkpoint).value()->hash() == session.hash());
	record.steps.at(2).input = flow::DuelAction{flow::NormalSummonAction{hand[3], Column::C1, {hand[0], hand[0]}, domain::NormalSummonType::SET}};
	const auto mismatch = flow::MatchReplay::run(94, cards, record);
	REQUIRE_FALSE(mismatch.has_value());
	CHECK(mismatch.error().reason == flow::MatchReplay::Mismatch::INPUT);
	CHECK(mismatch.error().step == 2);
}

TEST_CASE("flow::SpecialSummon 主动特召校验、宣言与成功记账")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Reason = domain::RejectReason;
	using Request = flow::DecisionRequest;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode alternative{38517737}, white{89631139}, cyber{70095154}, judgment{41420027}, torrential{53582587}, reborn{83764718};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{alternative, white, cyber, judgment, torrential, reborn}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(12, white);
	}
	config.hand_size = 5;
	flow::MatchRecord record;
	flow::DuelSession session{101, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	const auto& other = setup.state.player_boards[1].selection_order;
	setup.state.cards.at(hand[0]).code = alternative;
	setup.state.cards.at(hand[1]).code = alternative;
	setup.state.cards.at(hand[4]).code = reborn;
	const domain::MonsterPlacement placement{Column::C3, Position::FACE_UP_DEFENSE};
	flow::SpecialSummonAction action
	{
			hand[0],
			dsl::SummonProcedureRef{alternative, 0},
			flow::SpecialSummonAction::input_type{{{hand[3]}}},
			domain::RelativePlayer::SELF,
			placement
	};
	const auto reject = [&](const flow::SpecialSummonAction& invalid, const Reason expected = Reason::INVALID_TARGET)
	{
		const auto before = session.hash();
		const auto steps = record.steps.size();
		const auto result = session.start(invalid);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == expected);
		CHECK(record.steps.size() == steps);
		CHECK(session.hash() == before);
		CHECK(session.take_disclosures().empty());
	};
	const auto reveal = [&]
	{
		const auto shown = session.take_disclosures();
		REQUIRE(shown.size() == 1);
		CHECK(shown.front().viewers == utility::EnumMask{second});
		CHECK(shown.front().cards == std::vector{white});
	};

	SUBCASE("拒绝错误来源、路线、输入与落点,可以在同一轮次更正")
	{
		reject(action, Reason::WRONG_PHASE);
		setup.normal_summoned = true;
		setup.state.cards.at(hand[2]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(setup).has_value());
		auto bad = action;
		bad.card = {};
		reject(bad);
		bad.card = other[0];
		reject(bad, Reason::NOT_YOUR_TURN);
		bad = action;
		bad.route = dsl::EffectRef{alternative, 0};
		reject(bad);
		bad = action;
		// 同调素材不能替代亚白龙的展示输入,拒绝后不支付也不消耗本轮机会
		bad.parameters = flow::SpecialSummonAction::synchro_materials_type{hand[2], {hand[3]}};
		reject(bad);
		bad = action;
		std::get<flow::SpecialSummonAction::input_type>(bad.parameters).groups = {};
		reject(bad);
		std::get<flow::SpecialSummonAction::input_type>(bad.parameters).groups = {{hand[3]}, {hand[3]}};
		reject(bad);
		for (const auto handle: {flow::Handle{}, hand[1], hand[2], other[0]})
		{
			std::get<flow::SpecialSummonAction::input_type>(bad.parameters).groups = {{handle}};
			reject(bad);
		}
		bad = action;
		bad.player = domain::RelativePlayer::OPPONENT;
		reject(bad);
		bad = action;
		bad.placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
		reject(bad);
		bad.placement = domain::MonsterPlacement{static_cast<Column>(99), Position::FACE_UP_ATTACK};
		reject(bad);
		bad.placement = domain::MonsterPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		reject(bad, Reason::WRONG_POSITION);
		bad.placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
		reject(bad, Reason::ZONE_OCCUPIED);
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		reveal();
		CHECK(std::get<flow::SpecialSummonAction>(std::get<flow::DuelAction>(record.steps.back().input)) == action);
		const auto result = session.snapshot().value();
		CHECK(result.normal_summoned);
		const auto& summoned = result.state.cards.at(hand[0]);
		CHECK(summoned.placement == domain::Placement{placement});
		CHECK(summoned.summon_record.method == domain::SummonMethod::RULE_SPECIAL);
		CHECK(summoned.summon_record.materials.empty());
		CHECK(domain::zone_of(summoned.summon_record.from) == domain::Zone::HAND);
		CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		CHECK(domain::zone_of(result.state.cards.at(hand[3]).placement) == domain::Zone::HAND);
	}
	SUBCASE("满场时拒绝展示")
	{
		auto& deck = setup.state.player_boards[0].deck_zones;
		for (const auto column: domain::field_columns)
		{
			setup.state.cards.at(deck.back()).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
			deck.pop_back();
		}
		REQUIRE(session.restore(setup).has_value());
		reject(action, Reason::ZONE_OCCUPIED);
	}
	SUBCASE("亚白龙展示后神宣无效,同回合可再次展示并特召另一张")
	{
		setup.state.cards.at(other[0]).code = judgment;
		setup.state.cards.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		reveal();
		const auto pending = session.pending().value();
		REQUIRE(pending.player == second);
		const auto response = std::get<Request::ChainResponseDecision>(pending.payload);
		REQUIRE(response.candidates.size() == 1);
		CHECK(response.candidates.front().effect == dsl::EffectRef{judgment, 0});
		CHECK_FALSE(session.start(action).has_value());
		CHECK_FALSE(session.snapshot().has_value());
		const auto replay = flow::MatchReplay::run(102, cards, record).value();
		REQUIRE(replay->pending().has_value());
		CHECK(replay->take_disclosures().empty());
		REQUIRE(checked_status(session.reply(second, pending.id, {0})) == Status::IDLE);
		REQUIRE(checked_status(replay->reply(second, replay->pending()->id, {0})) == Status::IDLE);
		CHECK(replay->hash() == session.hash());
		const auto failed = session.snapshot().value();
		CHECK(failed.state.limited_special_summons[0].empty());
		const auto& negated = failed.state.cards.at(hand[0]);
		CHECK(domain::zone_of(negated.placement) == domain::Zone::GRAVEYARD);
		CHECK(negated.move_provenance.reason.contains(domain::Reason::DESTROY));
		CHECK_FALSE(negated.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		CHECK_FALSE(session.start(flow::ActivateAction{hand[4], {reborn, 0}}).has_value());
		action.card = hand[1];
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		reveal();
		CHECK(session.snapshot()->state.limited_special_summons[0] == std::vector{alternative});
	}
	SUBCASE("特召成功后激流葬立即破坏,同名次数保留且可苏生")
	{
		setup.state.cards.at(other[0]).code = torrential;
		setup.state.cards.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		reveal();
		const auto pending = session.pending().value();
		CHECK(std::get<Request::ChainResponseDecision>(pending.payload).candidates.at(0).effect.code == torrential);
		REQUIRE(checked_status(session.reply(second, pending.id, {0})) == Status::IDLE);
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		const auto& departed = checkpoint.snapshot.state.cards.at(hand[0]);
		CHECK(domain::zone_of(departed.placement) == domain::Zone::GRAVEYARD);
		CHECK(departed.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		action.card = hand[1];
		reject(action, Reason::ALREADY_PERFORMED);
		auto invalid = checkpoint.snapshot;
		invalid.state.limited_special_summons[0].push_back(alternative);
		CHECK_FALSE(session.restore(invalid).has_value());
		REQUIRE(session.restore(checkpoint.snapshot).has_value());
		reject(action, Reason::ALREADY_PERFORMED);
		REQUIRE(checked_status(session.start(flow::ActivateAction{hand[4], {reborn, 0}})) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
		CHECK(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates == flow::handles_type{hand[0]});
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::IDLE);
		CHECK(session.snapshot()->state.cards.at(hand[0]).summon_record.method == domain::SummonMethod::EFFECT_SPECIAL);
		CHECK(flow::MatchReplay::run(103, cards, record, &checkpoint).value()->hash() == session.hash());
		auto tampered = checkpoint;
		tampered.snapshot.state.limited_special_summons[0].clear();
		const auto mismatch = flow::MatchReplay::run(104, cards, record, &tampered);
		REQUIRE_FALSE(mismatch.has_value());
		CHECK(mismatch.error().reason == flow::MatchReplay::Mismatch::STATE);
	}
	SUBCASE("对方有怪兽时亚白龙②由玩家主动发动,回合切换后重置限次")
	{
		setup.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		reveal();
		REQUIRE(checked_status(session.start(flow::ActivateAction{hand[0], {alternative, 1}})) == Status::WAITING);
		CHECK(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates == flow::handles_type{other[0]});
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::IDLE);
		CHECK(domain::zone_of(session.snapshot()->state.cards.at(other[0]).placement) == domain::Zone::GRAVEYARD);
		CHECK_FALSE(session.snapshot()->normal_summoned);
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{domain::Phase::END})) == Status::IDLE);
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{})) == Status::IDLE);
		CHECK(session.snapshot()->turn_player == second);
		CHECK(session.snapshot()->state.limited_special_summons[0].empty());
	}
	SUBCASE("电子龙在主要阶段二按未分类效果主动出场,召唤无效后可再试")
	{
		setup.phase = domain::Phase::MAIN_2;
		setup.state.cards.at(hand[0]).code = cyber;
		setup.state.cards.at(hand[1]).code = cyber;
		action.route = dsl::EffectRef{cyber, 0};
		std::get<flow::SpecialSummonAction::input_type>(action.parameters).groups.clear();
		REQUIRE(session.restore(setup).has_value());
		reject(action);
		setup.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		setup.state.cards.at(other[1]).code = judgment;
		setup.state.cards.at(other[1]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		CHECK(session.take_disclosures().empty());
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		action.card = hand[1];
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.cards.at(hand[1]).summon_record.method == domain::SummonMethod::EFFECT_SPECIAL);
		CHECK(result.state.limited_special_summons[0].empty());
		CHECK_FALSE(result.normal_summoned);
	}
	CHECK(flow::MatchReplay::run(105, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::SpecialSummon 两条无输入路线按定义重放,成功限次按卡名共享")
{
	// 只复现宵暗的使者选择属性后除外该属性全部怪兽的分派,用两条限次手续验证共享计数
	constexpr domain::CardCode code{70500081}, white{89631139};
	const test::TempDirectory directory{"cg-match-special-summon-routes"};
	test::write_script(directory.path(),
	                   "70500081.json",
	                   R"({
		"identity":{"monster":{"tags":["SPECIAL_SUMMON"],"attribute":"DARK","race":"WARRIOR","level":8,"attack":3000,"defense":2500}},
		"summons":[
			{"method":"special","source_zones":["HAND"],"once_per_turn":true,"cost":[
				{"call":"banish","args":{"face_down":false,"cards":{"call":"find_cards","args":{
					"players":["SELF"],"zones":["GRAVEYARD"],"filter":{"call":"is_attribute","args":{"card":{"call":"$"},"attribute":"LIGHT"}}
				}}}}
			]},
			{"method":"special","source_zones":["HAND"],"once_per_turn":true,"cost":[
				{"call":"banish","args":{"face_down":false,"cards":{"call":"find_cards","args":{
					"players":["SELF"],"zones":["GRAVEYARD"],"filter":{"call":"is_attribute","args":{"card":{"call":"$"},"attribute":"DARK"}}
				}}}}
			]}
		]
	})");
	const test::TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code, white}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(8, code);
	}
	flow::MatchRecord record;
	flow::DuelSession session{110, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	setup.state.cards.at(hand.at(2)).code = white;
	setup.state.cards.at(hand.at(2)).placement = domain::GraveyardPlacement{};
	setup.state.cards.at(hand.at(3)).placement = domain::GraveyardPlacement{};
	REQUIRE(session.restore(setup).has_value());

	std::array menu{dsl::SummonProcedureRef{code, 1}, dsl::SummonProcedureRef{code, 0}};
	const flow::SpecialSummonAction action{
			.card = hand[0],
			.route = menu.front(),
			.parameters = {},
			.player = domain::RelativePlayer::SELF,
			.placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK}
	};
	REQUIRE(checked_status(session.start(action)) == Status::IDLE);
	const auto result = session.snapshot().value();
	CHECK(domain::zone_of(result.state.cards.at(hand[2]).placement) == domain::Zone::GRAVEYARD);
	CHECK(domain::zone_of(result.state.cards.at(hand[3]).placement) == domain::Zone::BANISHED);
	CHECK(result.state.cards.at(hand[3]).move_provenance.reason.contains(domain::Reason::COST));
	CHECK(result.state.cards.at(hand[0]).summon_record.materials.empty());
	std::ranges::reverse(menu);
	auto other = action;
	other.card = hand[1];
	other.route = menu.front();
	other.placement = domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK};
	const auto rejected = session.start(other);
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::ALREADY_PERFORMED);
	CHECK(flow::MatchReplay::run(111, cards, record).value()->hash() == session.hash());
	auto& saved = std::get<flow::SpecialSummonAction>(std::get<flow::DuelAction>(record.steps.back().input));
	CHECK(saved == action);
	saved.route = menu.front();
	const auto changed = flow::MatchReplay::run(112, cards, record);
	REQUIRE_FALSE(changed.has_value());
	CHECK(changed.error().reason == flow::MatchReplay::Mismatch::STATE);
	saved.route = dsl::SummonProcedureRef{code, 2};
	const auto invalid = flow::MatchReplay::run(113, cards, record);
	REQUIRE_FALSE(invalid.has_value());
	CHECK(invalid.error().reason == flow::MatchReplay::Mismatch::INPUT);
}

TEST_CASE("flow::SpecialSummon 未分类效果按支付后的来源记录出场,按效果限制同名实例")
{
	// 复现机甲要塞将自身作为支付的一部分送墓,另用限次声明检查未分类效果的记账路径
	constexpr domain::CardCode code{70500082};
	const test::TempDirectory directory{"cg-match-special-summon-payment"};
	test::write_script(directory.path(),
	                   "70500082.json",
	                   R"({
		"identity":{"monster":{"tags":["EFFECT"],"attribute":"EARTH","race":"MACHINE","level":7,"attack":2500,"defense":1600}},
		"effects":[{"type":"unclassified_special_summon","source_zones":["HAND","GRAVEYARD"],
			"usage":{"kind":"TURN_PER_NAME","count":1,"verb":"APPLY"},
			"inputs":[{"type":"cards","bind":"selected","players":["SELF"],"zones":["HAND"],"min":2,"max":2}],
			"cost":[{"call":"discard","args":{"cards":{"var":"selected"}}}]
		}]
	})");
	const test::TestEnvironment environment{std::array{directory.path()}};
	const auto cards = environment.library.build(std::array{code}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(8, code);
	}
	flow::MatchRecord record;
	flow::DuelSession session{121, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	REQUIRE(session.restore(setup).has_value());
	flow::SpecialSummonAction action{
			.card = hand[0],
			.route = dsl::EffectRef{code, 0},
			.parameters = flow::SpecialSummonAction::input_type{{{hand[0], hand[1]}}},
			.player = domain::RelativePlayer::SELF,
			.placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK}
	};
	REQUIRE(checked_status(session.start(action)) == Status::IDLE);
	const auto result = session.snapshot().value();
	const auto& summoned = result.state.cards.at(hand[0]);
	CHECK(domain::zone_of(summoned.summon_record.from) == domain::Zone::GRAVEYARD);
	CHECK(summoned.summon_record.materials.empty());
	CHECK(summoned.move_provenance.reason.contains(domain::Reason::SUMMON));
	CHECK(result.state.cards.at(hand[1]).move_provenance.reason.contains(domain::Reason::DISCARD));
	CHECK(result.state.limited_special_summons[0].empty());
	REQUIRE(summoned.effect_uses.size() == 1);
	CHECK(summoned.effect_uses.front().count == 1);
	REQUIRE(session.restore(result).has_value());
	action.card = hand[2];
	std::get<flow::SpecialSummonAction::input_type>(action.parameters).groups = {{hand[2], hand[3]}};
	action.placement = domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK};
	const auto rejected = session.start(action);
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::ALREADY_PERFORMED);
	CHECK(flow::MatchReplay::run(122, cards, record).value()->hash() == session.hash());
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
		flow::NormalSummonAction action{summon, Column::C3, {hand[1], hand[4]}, domain::NormalSummonType::SUMMON};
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
		CHECK(location.candidates == Request::MonsterLocationDecision::candidates_type{domain::MonsterLocation{Column::C4}});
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
	CHECK(location.candidates == Request::MonsterLocationDecision::candidates_type{domain::MonsterLocation{Column::C2}, domain::MonsterLocation{Column::C5}});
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
	for (const auto destination: std::array<std::optional<domain::Phase>, 6>{domain::Phase::STANDBY, domain::Phase::MAIN_1, domain::Phase::END, std::nullopt, domain::Phase::STANDBY,
	                                                                         domain::Phase::MAIN_1})
	{
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{destination})) == Status::IDLE);
	}
	REQUIRE(viewer.view().value().phase == domain::Phase::MAIN_1);
	const auto options = viewer.action_context().value();
	const auto phases = test::choices<action::AdvancePhase>({Status::IDLE, viewer.view().value(), {}, options});
	REQUIRE(phases.size() == 2);
	CHECK(phases[0].destination == domain::Phase::BATTLE);
	CHECK(phases[1].destination == domain::Phase::END);

	const flow::DuelAction invalid{flow::AdvancePhaseAction{domain::Phase::MAIN_2}};
	CHECK_FALSE(session.start(invalid).has_value());
	CHECK_FALSE(viewer.start(options.id, action::AdvancePhase{}).has_value());
	CHECK(viewer.action_context().value() == options);
	CHECK(record.steps.size() == 7);

	REQUIRE(checked_status(viewer.start(options.id, phases[1])) == Status::IDLE);
	CHECK(viewer.view().value().phase == domain::Phase::END);
	CHECK_FALSE(viewer.start(options.id, phases[0]).has_value());
	REQUIRE(record.steps.size() == 8);
	auto& input = std::get<flow::DuelAction>(record.steps.back().input);
	CHECK(std::get<flow::AdvancePhaseAction>(input).destination == domain::Phase::END);
	CHECK(flow::MatchReplay::run(46, cards, record).value()->hash() == session.hash());

	auto incomplete = record;
	incomplete.steps[1].input = flow::DuelAction{flow::AdvancePhaseAction{}};
	CHECK_FALSE(flow::MatchReplay::run(46, cards, incomplete));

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
	for (const auto phase: {domain::Phase::STANDBY, domain::Phase::MAIN_1})
	{
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{phase})) == Status::IDLE);
	}

	const flow::DuelAction activate{flow::ActivateAction{session.snapshot()->state.player_boards[0].selection_order.front(), {broken, 0}}};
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
		const auto activate = participant.action_context().value();
		REQUIRE(checked_status(participant.start(activate.id, activate.activations.at(0))) == Status::WAITING);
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
	std::array<flow::Handle, 2> rats{};
	for (const auto player: {first, second})
	{
		REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{domain::Phase::STANDBY})) == Status::IDLE);
		REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{domain::Phase::MAIN_1})) == Status::IDLE);
		auto& rat_handle = rats[std::to_underlying(player)];
		rat_handle = live.snapshot()->state.player_boards[std::to_underlying(player)].selection_order.front();
		REQUIRE(checked_status(live.start(flow::NormalSummonAction{rat_handle, domain::FieldColumn::C1, {}, domain::NormalSummonType::SUMMON})) == Status::IDLE);
		if (player == first)
		{
			REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{domain::Phase::END})) == Status::IDLE);
			REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{std::nullopt})) == Status::IDLE);
		}
	}
	REQUIRE(checked_status(live.start(flow::AdvancePhaseAction{domain::Phase::BATTLE})) == Status::IDLE);
	REQUIRE(checked_status(live.start(flow::DeclareAttackAction{rats[1], rats[0]})) == Status::WAITING);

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
			REQUIRE(domain::column_of(location.candidates.at(0)) == domain::FieldColumn::C1);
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
	CHECK(owner.start({}, action::AdvancePhase{}).error().reason == domain::RejectReason::NOT_INITIALIZED);
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	const auto advance = owner.action_context().value();
	CHECK(owner.action_context()->activations.empty());
	REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{domain::Phase::STANDBY})) == Status::IDLE);
	CHECK_FALSE(owner.start(advance.id, action::AdvancePhase{domain::Phase::MAIN_1}).has_value());
	const auto next = owner.action_context().value();
	REQUIRE(checked_status(owner.start(next.id, action::AdvancePhase{domain::Phase::MAIN_1})) == Status::IDLE);
	const auto snapshot = session.snapshot().value();
	const auto before = owner.action_context().value();
	REQUIRE(session.restore(snapshot).has_value());
	owner.reset();
	const auto current = owner.action_context().value();
	CHECK(current.id != before.id);
	CHECK(current.activations == before.activations);
	const auto hash = session.hash();
	auto foreign = current.id;
	++foreign.session;
	CHECK_FALSE(owner.start(foreign, current.activations.at(0)).has_value());
	CHECK_FALSE(owner.start(before.id, current.activations.at(0)).has_value());
	CHECK_FALSE(opponent.start(current.id, current.activations.at(0)).has_value());
	CHECK_FALSE(owner.start(current.id, action::Activate{{domain::Player::FIRST, domain::Zone::HAND, {}, 99}, {spell, 0}}).has_value());
	CHECK(session.hash() == hash);
	CHECK(owner.action_context().value() == current);
	REQUIRE(checked_status(owner.start(current.id, current.activations.at(0))) == Status::WAITING);
	REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
	const auto prompt = owner.pending().value().value();
	CHECK_FALSE(owner.action_context().has_value());
	CHECK_FALSE(owner.start(current.id, current.activations.at(0)).has_value());
	CHECK(owner.pending().value().value().id == prompt.id);
	REQUIRE(checked_status(owner.reply(prompt.id, {0})) == Status::IDLE);
	CHECK_FALSE(owner.start(current.id, current.activations.at(0)).has_value());
	CHECK(owner.action_context().value().id != current.id);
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
	const auto update = [&]() -> service::PlayerUpdate
	{
		return {Status::IDLE, participant.view().value(), {}, participant.action_context()};
	};
	const auto reject = [&](const flow::PlayerAction& choice)
	{
		const auto id = participant.action_context()->id;
		const auto hash = session.hash();
		CHECK_FALSE(participant.start(id, choice));
		CHECK(session.hash() == hash);
		CHECK(participant.action_context()->id == id);
	};
	const auto submit = [&](const flow::PlayerAction& choice)
	{
		REQUIRE(checked_status(participant.start(participant.action_context()->id, choice)) == Status::IDLE);
		return session.snapshot().value();
	};

	SUBCASE("盖放魔法卡,提交末项")
	{
		const auto choices = test::choices<action::SetSpellTrap>(update());
		REQUIRE(choices.size() == 5);
		const auto& set = choices.back();
		CHECK(zone->cards.at(set.card.index.value()).code == spell);
		CHECK(std::get<domain::SpellTrapPlacement>(set.placement).column == Column::C5);
		reject(action::SetSpellTrap{set.card, domain::SpellTrapPlacement{Column::C5, Position::FACE_UP_ATTACK}});
		reject(action::SetSpellTrap{set.card, domain::SpellTrapPlacement{Column{99}, Position::FACE_DOWN_DEFENSE}});
		reject(action::SetSpellTrap{{second, domain::Zone::HAND, {}, 0}, set.placement});
		const auto final = submit(set);
		CHECK(final.state.cards.at(hand[3]).placement == set.placement);
	}

	SUBCASE("上级盖放,两只祭品包含里侧怪兽")
	{
		client::Session client{4, first};
		REQUIRE(client.apply(update()));
		const auto source = std::ranges::find(zone->cards, tribute, &flow::PlayerView::Card::code);
		REQUIRE(source != zone->cards.end());
		const auto index = static_cast<std::size_t>(source - zone->cards.begin());
		REQUIRE(client.begin_normal_summon({first, domain::Zone::HAND, {}, index}, domain::NormalSummonType::SET));
		REQUIRE(client.toggle_tribute({first, domain::Zone::MONSTER, Column::C1, {}}));
		REQUIRE(client.toggle_tribute({first, domain::Zone::MONSTER, Column::C2, {}}));
		REQUIRE(client.select_column(Column::C5));
		const auto summon = std::get<action::NormalSummon>(client.confirm().value().action);
		CHECK(zone->cards.at(summon.card.index.value()).code == tribute);
		CHECK(std::ranges::contains(summon.tributes, Column::C1, &flow::CardLocation::column));
		CHECK(std::ranges::contains(summon.tributes, Column::C2, &flow::CardLocation::column));
		const auto final = submit(summon);
		CHECK(domain::zone_of(final.state.cards.at(hand[0]).placement) == domain::Zone::GRAVEYARD);
		CHECK(domain::zone_of(final.state.cards.at(hand[1]).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.cards.at(hand[2]).placement == domain::Placement{domain::MonsterPlacement{Column::C5, Position::FACE_DOWN_DEFENSE}});
	}

	SUBCASE("过滤不可用项后反转召唤和改变表示形式")
	{
		const auto before = update();
		const auto flip = test::choices<action::FlipSummon>(before);
		const auto change = test::choices<action::ChangePosition>(before);
		REQUIRE(flip.size() == 1);
		CHECK(flip.front().card.column == Column::C2);
		REQUIRE(change.size() == 1);
		const auto& choice = change.front();
		CHECK(choice.card.column == Column::C1);
		CHECK(choice.position == Position::FACE_UP_DEFENSE);
		const auto changed = submit(choice);
		CHECK(std::get<domain::MonsterPlacement>(changed.state.cards.at(hand[0]).placement).position == choice.position);
		CHECK_FALSE(participant.start(before.actions->id, flip.front()));
		const auto flipped = submit(test::choices<action::FlipSummon>(update()).at(0));
		CHECK(std::get<domain::MonsterPlacement>(flipped.state.cards.at(hand[1]).placement).position == Position::FACE_UP_ATTACK);
	}

	SUBCASE("替换里侧目标身份后可见攻击候选相同")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
		REQUIRE(session.restore(setup).has_value());
		participant.reset();
		const auto original = test::choices<action::DeclareAttack>(update());
		setup.state.cards.at(other.front()).code = tribute;
		REQUIRE(session.restore(setup).has_value());
		participant.reset();
		const auto view = test::choices<action::DeclareAttack>(update());
		CHECK(view == original);
		REQUIRE(view.size() == 1);
		const auto& attack = view.front();
		CHECK(attack.attacker.column == Column::C1);
		REQUIRE(attack.target.has_value());
		CHECK(attack.target->player == second);
		CHECK(attack.target->column == Column::C4);
		CHECK_FALSE(attack.target->index.has_value());
		reject(action::DeclareAttack{*attack.target, attack.attacker});
		reject(action::DeclareAttack{attack.attacker, attack.attacker});
		reject(action::DeclareAttack{attack.attacker, std::nullopt});
		reject(action::DeclareAttack{attack.attacker, flow::CardLocation{second, domain::Zone::MONSTER, Column::C3, {}}});
		const auto final = submit(attack);
		CHECK(final.state.player_boards[0].life_points == config.life_points - 1000);
	}
}
