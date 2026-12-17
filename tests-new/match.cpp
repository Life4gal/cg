#include <algorithm>
#include <array>
#include <ranges>
#include <variant>

#include <cg/flow/match_driver.hpp>
#include <cg/flow/match_record.hpp>

#include "support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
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
	REQUIRE(live.initialize().value() == Status::IDLE);
	for (int i = 0; i < 2; ++i)
	{
		REQUIRE(live.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).value() == Status::IDLE);
	}
	REQUIRE(restored.restore(live.snapshot().value()).has_value());
	const auto action = live.expand(Action::ACTIVATE).value().front().action;
	REQUIRE(live.start(action).value() == Status::WAITING);
	REQUIRE(restored.start(action).value() == Status::WAITING);
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	const auto original = live.pending().value();
	const auto replay = restored.pending().value();
	CHECK(std::get<Selection>(original.payload).candidates == std::get<Selection>(replay.payload).candidates);
}

TEST_CASE("flow::Match 从初始化经目录和玩家答复推进到终局,按权威输入逐步重放")
{
	constexpr domain::CardCode reveal{70500072}, monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reveal, monster});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.seed = 42;
	config.life_points = 1000;
	config.decks[0].assign(10, reveal);
	config.decks[1].assign(10, monster);
	flow::MatchDriver live{1, *cards, config};
	flow::DuelSession replay{2, *cards, config};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	CHECK(live.reconnect(first).error().reason == domain::RejectReason::NOT_INITIALIZED);

	// 独立的权威会话按相同动作推进,同时核对两名接收者的输出
	const auto observe = [&](const flow::MatchUpdate& update, const Status replay_status)
	{
		REQUIRE_FALSE(update.execution_error.has_value());
		const auto status = update.first.status;
		REQUIRE(status == replay_status);
		REQUIRE(update.second.status == replay_status);
		CHECK(live.hash() == replay.hash());
		const auto batch = replay.take_disclosures();
		const auto& left = update.first.view;
		const auto& right = update.second.view;
		CHECK(left.viewer == first);
		CHECK(right.viewer == second);
		CHECK(left.turn_player == right.turn_player);
		CHECK(left.phase == right.phase);
		CHECK(left.life_points == right.life_points);
		CHECK(left.outcome.has_value() == (status == Status::FINISHED));
		CHECK(right.outcome.has_value() == (status == Status::FINISHED));
		if (status == Status::WAITING)
		{
			REQUIRE(batch.size() == 2);
			REQUIRE(left.disclosures.size() == 1);
			REQUIRE(right.disclosures.size() == 2);
			CHECK(left.disclosures.front().cards == batch.front().cards);
			CHECK(right.disclosures.back().cards == batch.back().cards);
			CHECK(update.first.pending.value().has_value());
			CHECK_FALSE(update.second.pending.value().has_value());
			CHECK_FALSE(live.expand(first, Action::ADVANCE_PHASE).has_value());
			CHECK_FALSE(live.snapshot().has_value());
		}
		else
		{
			CHECK(batch.empty());
			CHECK(left.disclosures.empty());
			CHECK(right.disclosures.empty());
			CHECK_FALSE(update.first.pending.value().has_value());
			CHECK_FALSE(update.second.pending.value().has_value());
		}
		if (status == Status::FINISHED)
		{
			for (const auto* view: {&left, &right})
			{
				REQUIRE(view->outcome.has_value());
				CHECK(view->outcome->winner == domain::Player::SECOND);
				CHECK(view->outcome->reason == domain::WinReason::LIFE_POINTS);
				CHECK(view->life_points[0] == 0);
			}
		}
	};
	auto current = live.initialize().value();
	REQUIRE(current.first.status == Status::IDLE);
	observe(current, replay.initialize().value());
	CHECK_FALSE(live.initialize().has_value());
	const auto initial = live.snapshot().value();
	const auto start = [&](const Action kind, const Status expected = Status::IDLE)
	{
		CAPTURE(kind);
		const auto actor = current.first.view.turn_player;
		const auto view = live.expand(actor, kind).value().value();
		CHECK(view.player == actor);
		CHECK(view.id.action == kind);
		CHECK_FALSE(live.expand(domain::opponent_of(actor), kind).value().has_value());
		REQUIRE_FALSE(view.candidates.empty());
		if (kind == Action::ACTIVATE)
		{
			const auto& activate = std::get<View::Activate>(view.candidates.front());
			CHECK(activate.card.zone == domain::Zone::HAND);
			CHECK(activate.card.index == 0);
			CHECK(activate.effect.code == reveal);
		}
		if (kind == Action::DECLARE_ATTACK)
		{
			const auto& attack = std::get<View::DeclareAttack>(view.candidates.front());
			CHECK(attack.attacker.player == second);
			CHECK_FALSE(attack.target.has_value());
		}
		current = live.start(actor, view.id, 0).value();
		REQUIRE(current.first.status == expected);
		const auto entries = replay.expand(kind).value();
		const auto entry = std::ranges::find(entries, true, &flow::CatalogEntry::available);
		REQUIRE(entry != entries.end());
		REQUIRE(flow::catalog_action_of(entry->action) == kind);
		observe(current, replay.start(entry->action).value());
	};

	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::ACTIVATE, Status::WAITING);
	const auto prompt = current.first.pending.value().value();
	CHECK_FALSE(live.restore(initial).has_value());
	CHECK_FALSE(live.reply(second, prompt.id, {0}).has_value());
	CHECK_FALSE(live.reply(first, prompt.id, {}).has_value());
	const auto rejoined = live.reconnect(first).value();
	CHECK(rejoined.view.disclosures.empty());
	CHECK(rejoined.pending.value().value().id == prompt.id);
	const auto opponent = live.reconnect(second).value();
	CHECK(opponent.view.disclosures.empty());
	CHECK_FALSE(opponent.pending.value().has_value());
	const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
	REQUIRE_FALSE(selection.candidates.empty());
	const auto request = replay.pending().value();
	REQUIRE(request.player == prompt.player);
	CHECK(request.id != prompt.id);
	// 普通手牌选择的玩家下标与权威下标一致,重放使用本局请求编号。
	current = live.reply(first, rejoined.pending.value().value().id, {0}).value();
	REQUIRE(current.first.status == Status::IDLE);
	observe(current, replay.reply(request.player, request.id, {0}).value());
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	REQUIRE(current.second.view.turn_player == second);
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::NORMAL_SUMMON);
	start(Action::ADVANCE_PHASE);
	start(Action::DECLARE_ATTACK, Status::FINISHED);
	CHECK_FALSE(live.expand(second, Action::ADVANCE_PHASE).value().has_value());
	CHECK(replay.catalog().value().empty());
	CHECK(live.snapshot().value().random_sequence == replay.snapshot().value().random_sequence);
	const auto finished = live.snapshot().value();
	CHECK(live.restore(initial).value().first.status == Status::IDLE);
	CHECK(live.restore(finished).value().second.status == Status::FINISHED);
	CHECK(live.reconnect(first).value().view.outcome.value().winner == second);
}

TEST_CASE("flow::MatchReplay 关闭原会话后从开局及空闲检查点重放到终局")
{
	using Replay = flow::MatchReplay;
	using Record = flow::MatchRecord;
	constexpr domain::CardCode reveal{70500072}, monster{70500001};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reveal, monster}).value();
	flow::DuelConfig config{};
	config.seed = 42;
	config.life_points = 1000;
	config.decks[0].assign(10, reveal);
	config.decks[1].assign(10, monster);
	Record record;
	Replay::Checkpoint checkpoint{};
	flow::Snapshot final{};
	{
		flow::MatchDriver match{20, cards, config, record};
		REQUIRE(match.initialize().value().first.status == Status::IDLE);
		const auto play = [&](const domain::Player player, const Action kind, const std::size_t index = 0)
		{
			const auto view = match.expand(player, kind).value().value();
			return match.start(player, view.id, index).value();
		};
		play(first, Action::ADVANCE_PHASE);
		play(first, Action::ADVANCE_PHASE);
		checkpoint = {record.steps.size() - 1, match.snapshot().value()};
		const auto prompt = play(first, Action::ACTIVATE, 1).first.pending.value().value();
		const auto count = record.steps.size();
		CHECK_FALSE(match.restore(checkpoint.snapshot).has_value());
		CHECK_FALSE(match.reply(second, prompt.id, {0}).has_value());
		CHECK_FALSE(match.reply(first, prompt.id, {}).has_value());
		CHECK(match.reconnect(first).value().pending.value().value().id == prompt.id);
		CHECK(record.steps.size() == count);
		REQUIRE(match.reply(first, prompt.id, {2}).value().first.status == Status::IDLE);
		play(first, Action::ADVANCE_PHASE);
		play(first, Action::ADVANCE_PHASE);
		play(second, Action::ADVANCE_PHASE);
		play(second, Action::ADVANCE_PHASE);
		play(second, Action::NORMAL_SUMMON, 2);
		play(second, Action::ADVANCE_PHASE);
		REQUIRE(play(second, Action::DECLARE_ATTACK).second.status == Status::FINISHED);
		final = match.snapshot().value();
	}
	REQUIRE(record.steps.size() == 12);
	CHECK(record.fingerprint == cards.fingerprint());
	CHECK(record.config.seed == config.seed);
	const auto& reply = std::get<Record::Reply>(record.steps.at(4).input);
	CHECK(reply.player == first);
	CHECK(reply.indices == std::vector<std::size_t>{2});
	for (const auto* start: std::array<const Replay::Checkpoint*, 2>{nullptr, &checkpoint})
	{
		const auto result = Replay::run(21, cards, record, start);
		REQUIRE(result.has_value());
		const auto actual = (*result)->snapshot().value();
		CHECK(actual.outcome.value().winner == second);
		CHECK(actual.outcome.value().reason == domain::WinReason::LIFE_POINTS);
		CHECK(actual.random_sequence == final.random_sequence);
		CHECK((*result)->hash() == record.steps.back().check.hash);
		CHECK((*result)->take_disclosures().empty());
	}

	SUBCASE("回放到等待点后使用本局编号继续")
	{
		record.steps.resize(4);
		auto replay = Replay::run(22, cards, record).value();
		const auto pending = replay->pending().value();
		CHECK(pending.id.session == 22);
		CHECK(replay->reply(first, pending.id, {2}).value() == Status::IDLE);
	}
	SUBCASE("从中间恢复时跳过前缀,完整重放定位首次偏差")
	{
		record.steps[1].check.hash ^= 1;
		std::get<Record::Reply>(record.steps[4].input).indices = {99};
		const auto full = Replay::run(23, cards, record);
		REQUIRE_FALSE(full.has_value());
		CHECK(full.error().step == 1);
		CHECK(full.error().reason == Replay::Mismatch::STATE);
		const auto suffix = Replay::run(24, cards, record, &checkpoint);
		REQUIRE_FALSE(suffix.has_value());
		CHECK(suffix.error().step == 4);
		CHECK(suffix.error().reason == Replay::Mismatch::INPUT);
	}
	SUBCASE("拒绝版本不兼容和卡集不匹配")
	{
		const auto other = environment.library.build(std::array{monster}).value();
		CHECK(Replay::run(25, other, record).error().reason == Replay::Mismatch::CARD_SET);
		record.version += 1;
		CHECK(Replay::run(26, cards, record).error().reason == Replay::Mismatch::VERSION);
	}
	SUBCASE("损坏的检查点在恢复前被拒绝")
	{
		auto broken = checkpoint;
		broken.snapshot.random_sequence.clear();
		CHECK(Replay::run(36, cards, record, &broken).error().reason == Replay::Mismatch::CHECKPOINT);
		auto& order = checkpoint.snapshot.state.player_boards[0].selection_order;
		order.at(1) = order.at(0);
		CHECK(Replay::run(37, cards, record, &checkpoint).error().reason == Replay::Mismatch::CHECKPOINT);
	}
	SUBCASE("检查点校验随机序列、同名实例次序和等待状态")
	{
		std::swap(checkpoint.snapshot.state.player_boards[0].selection_order.at(0), checkpoint.snapshot.state.player_boards[0].selection_order.at(1));
		CHECK(Replay::run(27, cards, record, &checkpoint).error().reason == Replay::Mismatch::ORDER);
		record.steps[checkpoint.step].check.random_hash ^= 1;
		CHECK(Replay::run(28, cards, record, &checkpoint).error().reason == Replay::Mismatch::RANDOM);
		checkpoint.step = 3;
		CHECK(Replay::run(29, cards, record, &checkpoint).error().reason == Replay::Mismatch::CHECKPOINT);
	}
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
	REQUIRE(baseline.initialize().has_value());
	auto setup = baseline.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	auto& board = setup.state.player_boards[0];
	setup.state.cards.at(board.selection_order.front()).code = shrine;
	const auto selected = board.deck_zones.at(2);
	setup.state.cards.at(selected).code = alternative;
	flow::MatchRecord record;
	{
		flow::MatchDriver match{31, cards, config, record};
		REQUIRE(match.restore(setup).has_value());
		const auto activate = match.expand(player, Action::ACTIVATE).value().value();
		const auto waiting = match.start(player, activate.id, 0).value();
		const auto& prompt = waiting.first.pending.value().value();
		const auto& selection = std::get<flow::PlayerDecisionView::DeckSelectionDecision>(prompt.payload);
		REQUIRE(selection.candidates.front() == alternative);
		REQUIRE(match.reply(player, prompt.id, {0}).value().first.status == Status::IDLE);
	}
	REQUIRE(record.steps.size() == 3);
	const auto& answer = std::get<flow::MatchRecord::Reply>(record.steps.back().input);
	CHECK(answer.indices == std::vector<std::size_t>{2});
	const auto replay = flow::MatchReplay::run(32, cards, record).value();
	CHECK(domain::zone_of(replay->snapshot().value().state.cards.at(selected).placement) == domain::Zone::GRAVEYARD);
	std::get<flow::MatchRecord::Reply>(record.steps.back().input).indices = {0};
	const auto changed = flow::MatchReplay::run(33, cards, record);
	REQUIRE_FALSE(changed.has_value());
	CHECK(changed.error().step == 2);
	CHECK(changed.error().reason == flow::MatchReplay::Mismatch::STATUS);
}

TEST_CASE("flow::MatchDriver 连续等待逐次转交应答权,重连保持同一问题")
{
	using Request = flow::PlayerDecisionView;
	constexpr auto defender = domain::Player::FIRST;
	constexpr auto attacker = domain::Player::SECOND;
	constexpr domain::CardCode cry{87025064}, dragon{89631139};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{cry, dragon}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, dragon);
	}
	flow::MatchDriver match{5, cards, config};
	REQUIRE(match.initialize().has_value());
	auto setup = match.snapshot().value();
	setup.turn_id = domain::TurnId{2};
	setup.turn_player = attacker;
	setup.phase = domain::Phase::BATTLE;
	std::vector<flow::Handle> hand;
	std::vector<flow::Handle> other;
	for (const auto& [handle, card]: setup.state.cards)
	{
		if (domain::zone_of(card.placement) == domain::Zone::HAND)
		{
			(card.owner == defender ? hand : other).push_back(handle);
		}
	}
	auto& spell = setup.state.cards.at(hand.at(0));
	spell.code = cry;
	spell.placement = domain::SpellTrapPlacement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE};
	setup.state.cards.at(hand.at(1)).placement = domain::GraveyardPlacement{};
	setup.state.cards.at(other.at(0)).placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
	REQUIRE(match.restore(setup).has_value());
	const auto attack = match.expand(attacker, Action::DECLARE_ATTACK).value().value();
	auto current = match.start(attacker, attack.id, 0).value();
	std::optional<flow::DecisionId> previous;
	const auto answer = [&]<typename Question>(const domain::Player player)
	{
		const auto& acting = player == defender ? current.first : current.second;
		const auto& observing = player == defender ? current.second : current.first;
		REQUIRE_FALSE(current.execution_error.has_value());
		REQUIRE(acting.status == Status::WAITING);
		REQUIRE(observing.status == Status::WAITING);
		CHECK_FALSE(observing.pending.value().has_value());
		const auto& prompt = acting.pending.value().value();
		REQUIRE(std::holds_alternative<Question>(prompt.payload));
		CHECK(prompt.player == player);
		if (previous)
		{
			CHECK_FALSE(match.reply(player, *previous, {0}).has_value());
		}
		const auto rejoined = match.reconnect(player).value();
		CHECK(rejoined.pending.value().value().id == prompt.id);
		CHECK_FALSE(match.reconnect(domain::opponent_of(player)).value().pending.value().has_value());
		previous = prompt.id;
		current = match.reply(player, prompt.id, {0}).value();
	};
	answer.operator()<Request::ChainResponseDecision>(defender);
	answer.operator()<Request::CardSelectionDecision>(defender);
	answer.operator()<Request::MonsterLocationDecision>(defender);
	answer.operator()<Request::MonsterPositionDecision>(defender);
	answer.operator()<Request::AttackReplayDecision>(attacker);
	CHECK(current.first.status == Status::IDLE);
	CHECK(current.second.status == Status::IDLE);
	CHECK_FALSE(current.first.pending.value().has_value());
	CHECK_FALSE(current.second.pending.value().has_value());
	CHECK(match.expand(attacker, Action::ADVANCE_PHASE).value().has_value());
}

TEST_CASE("flow::MatchDriver 重连保留双方已知身份,恢复成功才清空记忆")
{
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode moon{14087893}, monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{monster, moon}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}
	flow::DuelSession baseline{6, cards, config};
	REQUIRE(baseline.initialize().has_value());
	auto setup = baseline.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto hand_card = [&](const domain::Player player) -> flow::Snapshot::CardState&
	{
		const auto it = std::ranges::find_if(setup.state.cards,
		                                     [player](const auto& entry) noexcept -> bool
		                                     {
			                                     return entry.second.owner == player && domain::zone_of(entry.second.placement) == domain::Zone::HAND;
		                                     });
		REQUIRE(it != setup.state.cards.end());
		return it->second;
	};
	hand_card(first).code = moon;
	hand_card(second).placement = domain::MonsterPlacement{domain::FieldColumn::C3, domain::Position::FACE_UP_ATTACK};
	flow::MatchDriver match{7, cards, config};
	const auto visible = [](const flow::PlayerUpdate& update) -> std::optional<domain::CardCode>
	{
		const auto slot = std::ranges::find_if(update.view.field,
		                                       [](const flow::PlayerView::FieldSlot& entry) noexcept -> bool
		                                       {
			                                       return entry.player == second && entry.zone == domain::Zone::MONSTER && entry.column == domain::FieldColumn::C3;
		                                       });
		REQUIRE(slot != update.view.field.end());
		return slot->card.value().code;
	};
	const auto initial = match.restore(setup).value();
	CHECK(visible(initial.first) == monster);
	CHECK(visible(initial.second) == monster);
	const auto activate = match.expand(first, Action::ACTIVATE).value().value();
	const auto waiting = match.start(first, activate.id, 0).value();
	const auto covered = match.reply(first, waiting.first.pending.value().value().id, {0}).value();
	REQUIRE(covered.first.status == Status::IDLE);
	CHECK(visible(covered.first) == monster);
	CHECK(visible(covered.second) == monster);
	const auto snapshot = match.snapshot().value();
	const auto advance = match.expand(first, Action::ADVANCE_PHASE).value().value();
	const auto before = match.hash();
	auto invalid = snapshot;
	SUBCASE("牌组引用缺失")
	{
		invalid.state.cards.erase(invalid.state.player_boards[0].deck_zones.front());
	}
	SUBCASE("同一格位重复占用")
	{
		for (auto& card: invalid.state.cards | std::views::values)
		{
			if (card.controller == second && domain::zone_of(card.placement) == domain::Zone::HAND)
			{
				card.placement = domain::MonsterPlacement{domain::FieldColumn::C3, domain::Position::FACE_UP_ATTACK};
				break;
			}
		}
	}
	SUBCASE("召唤素材引用缺失")
	{
		invalid.state.cards.begin()->second.summon_record.materials.emplace_back();
	}
	CHECK_FALSE(match.restore(invalid).has_value());
	REQUIRE(match.hash() == before);
	CHECK(match.expand(first, Action::ADVANCE_PHASE).value().value() == advance);
	CHECK(visible(match.reconnect(first).value()) == monster);
	CHECK(visible(match.reconnect(second).value()) == monster);
	REQUIRE(match.start(first, advance.id, 0).has_value());
	const auto restored = match.restore(snapshot).value();
	CHECK_FALSE(visible(restored.first).has_value());
	CHECK_FALSE(visible(restored.second).has_value());
}

TEST_CASE("flow::MatchDriver 区分入口拒绝、规则执行失败和待答视图缺失")
{
	constexpr domain::CardCode broken{70500049}, draw{70500004}, watcher{70500060};
	constexpr auto player = domain::Player::FIRST;
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{broken, draw, watcher}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, broken);
	}
	flow::MatchRecord record;
	flow::MatchDriver match{8, cards, config, record};
	REQUIRE(match.initialize().has_value());
	auto setup = match.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	SUBCASE("已发动后失败,权威端取得诊断及双方实际局面")
	{
		REQUIRE(match.restore(setup).has_value());
		const auto activate = match.expand(player, Action::ACTIVATE).value().value();
		CHECK_FALSE(match.start(player, activate.id, activate.candidates.size()).has_value());
		const auto failed = match.start(player, activate.id, 0).value();
		CHECK(failed.execution_error.value().reason == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(failed.first.status == Status::IDLE);
		CHECK(failed.second.status == Status::IDLE);
		CHECK_FALSE(match.start(player, activate.id, 0).has_value());
		CHECK(match.snapshot().has_value());
		REQUIRE(record.steps.size() == 3);
		CHECK(record.steps.back().check.error == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(flow::MatchReplay::run(34, cards, record).value()->hash() == match.hash());
		record.steps.back().check.error.reset();
		CHECK(flow::MatchReplay::run(35, cards, record).error().reason == flow::MatchReplay::Mismatch::EXECUTION_ERROR);
	}
	SUBCASE("诱发排序仅向应答方报告待答视图缺失,权威会话保持等待")
	{
		bool placed = false;
		for (auto& card: setup.state.cards | std::views::values)
		{
			if (card.owner == player && domain::zone_of(card.placement) == domain::Zone::HAND)
			{
				card.code = placed ? draw : watcher;
				if (!placed)
				{
					card.placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
					placed = true;
				}
			}
		}
		REQUIRE(match.restore(setup).has_value());
		const auto activate = match.expand(player, Action::ACTIVATE).value().value();
		const auto update = match.start(player, activate.id, 0).value();
		CHECK_FALSE(update.execution_error.has_value());
		REQUIRE(update.first.status == Status::WAITING);
		REQUIRE_FALSE(update.first.pending.has_value());
		CHECK(update.first.pending.error() == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		CHECK_FALSE(update.second.pending.value().has_value());
		CHECK_FALSE(match.reconnect(player).value().pending.has_value());
		CHECK_FALSE(match.snapshot().has_value());
	}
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
	flow::PlayerViewBuilder owner{domain::Player::FIRST};
	constexpr auto player = domain::Player::FIRST;
	CHECK(session.expand_view(owner, Action::ACTIVATE).error().reason == domain::RejectReason::NOT_INITIALIZED);
	REQUIRE(session.initialize().value() == Status::IDLE);
	const auto advance = session.expand_view(owner, Action::ADVANCE_PHASE).value().value();
	CHECK_FALSE(session.expand_view(owner, Action::ACTIVATE).value().has_value());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).value() == Status::IDLE);
	CHECK_FALSE(session.start_view(player, advance.id, 0).has_value());
	const auto next = session.expand_view(owner, Action::ADVANCE_PHASE).value().value();
	REQUIRE(session.start_view(player, next.id, 0).value() == Status::IDLE);
	const auto snapshot = session.snapshot().value();
	const auto before = session.expand_view(owner, Action::ACTIVATE).value().value();
	REQUIRE(session.restore(snapshot).has_value());
	owner.reset();
	const auto current = session.expand_view(owner, Action::ACTIVATE).value().value();
	CHECK(current.id != before.id);
	CHECK(current.candidates == before.candidates);
	const auto hash = session.hash();
	auto foreign = current.id;
	++foreign.session;
	CHECK_FALSE(session.start_view(player, foreign, 0).has_value());
	CHECK_FALSE(session.start_view(player, before.id, 0).has_value());
	CHECK_FALSE(session.start_view(domain::Player::SECOND, current.id, 0).has_value());
	CHECK_FALSE(session.start_view(player, current.id, current.candidates.size()).has_value());
	CHECK(session.hash() == hash);
	CHECK(session.expand_view(owner, Action::ACTIVATE).value().value() == current);
	REQUIRE(session.start_view(player, current.id, 0).value() == Status::WAITING);
	const auto prompt = session.pending_view(owner).value().value();
	CHECK_FALSE(session.expand_view(owner, Action::ADVANCE_PHASE).has_value());
	CHECK_FALSE(session.start_view(player, current.id, 0).has_value());
	CHECK(session.pending_view(owner).value().value().id == prompt.id);
	REQUIRE(session.reply_view(player, prompt.id, {0}).value() == Status::IDLE);
	CHECK_FALSE(session.start_view(player, current.id, 0).has_value());
	CHECK(session.expand_view(owner, Action::ACTIVATE).value().value().id != current.id);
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
	flow::PlayerViewBuilder builder{first};
	REQUIRE(session.initialize().value() == Status::IDLE);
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
	const auto initial = session.player_view(builder).value();
	const auto zone = std::ranges::find_if(initial.zones,
	                                       [](const flow::PlayerView::Zone& pile) noexcept -> bool
	                                       {
		                                       return pile.player == first && pile.zone == domain::Zone::HAND;
	                                       });
	REQUIRE(zone != initial.zones.end());
	const auto submit = [&](const View& view, const std::size_t index)
	{
		REQUIRE(session.start_view(first, view.id, index).value() == Status::IDLE);
		return session.snapshot().value();
	};

	SUBCASE("盖放魔法卡,提交末项")
	{
		const auto view = session.expand_view(builder, Action::SET_SPELL_TRAP).value().value();
		REQUIRE(view.candidates.size() == 5);
		const auto& set = std::get<View::SetSpellTrap>(view.candidates.back());
		CHECK(zone->cards.at(set.card.index.value()).code == spell);
		CHECK(std::get<domain::SpellTrapPlacement>(set.placement).column == Column::C5);
		const auto final = submit(view, view.candidates.size() - 1);
		CHECK(final.state.cards.at(hand[3]).placement == set.placement);
	}

	SUBCASE("上级盖放,两只祭品包含里侧怪兽")
	{
		const auto view = session.expand_view(builder, Action::SET_SUMMON).value().value();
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
		const auto flip = session.expand_view(builder, Action::FLIP_SUMMON).value().value();
		const auto change = session.expand_view(builder, Action::CHANGE_POSITION).value().value();
		REQUIRE(flip.candidates.size() == 1);
		CHECK(std::get<View::FlipSummon>(flip.candidates.front()).card.column == Column::C2);
		REQUIRE(change.candidates.size() == 1);
		const auto& choice = std::get<View::ChangePosition>(change.candidates.front());
		CHECK(choice.card.column == Column::C1);
		CHECK(choice.position == Position::FACE_UP_DEFENSE);
		const auto changed = submit(change, 0);
		CHECK(std::get<domain::MonsterPlacement>(changed.state.cards.at(hand[0]).placement).position == choice.position);
		CHECK_FALSE(session.start_view(first, flip.id, 0).has_value());
		const auto flipped = submit(session.expand_view(builder, Action::FLIP_SUMMON).value().value(), 0);
		CHECK(std::get<domain::MonsterPlacement>(flipped.state.cards.at(hand[1]).placement).position == Position::FACE_UP_ATTACK);
	}

	SUBCASE("替换里侧目标身份后可见攻击候选相同")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
		REQUIRE(session.restore(setup).has_value());
		builder.reset();
		const auto original = session.expand_view(builder, Action::DECLARE_ATTACK).value().value();
		setup.state.cards.at(other.front()).code = tribute;
		REQUIRE(session.restore(setup).has_value());
		builder.reset();
		const auto view = session.expand_view(builder, Action::DECLARE_ATTACK).value().value();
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
