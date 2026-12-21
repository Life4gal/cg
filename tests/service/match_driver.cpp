#include <algorithm>
#include <array>
#include <ranges>
#include <variant>

#include <cg/service/match_driver.hpp>
#include <cg/flow/match_record.hpp>

#include "../support.hpp"
#include "../flow/session_checks.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using test::checked_status;
	using Status = flow::SessionStatus;
	namespace action = flow::action;
}

TEST_CASE("service::MatchDriver 从初始化经主动操作和玩家答复推进到终局,按权威输入逐步重放")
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
	service::MatchDriver live{1, *cards, config};
	flow::DuelSession replay{2, *cards, config};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	CHECK(live.reconnect(first).error().reason == domain::RejectReason::NOT_INITIALIZED);

	// 独立的权威会话按相同动作推进,同时核对两名接收者的输出
	const auto observe = [&](const service::MatchUpdate& update, const Status replay_status)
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
			REQUIRE(update.first.pending.value().has_value());
			if (std::holds_alternative<flow::PlayerDecisionView::FieldLocationDecision>(update.first.pending.value()->payload))
			{
				CHECK(batch.empty());
				CHECK(left.disclosures.empty());
				CHECK(right.disclosures.empty());
			}
			else
			{
				REQUIRE(batch.size() == 2);
				REQUIRE(left.disclosures.size() == 1);
				REQUIRE(right.disclosures.size() == 2);
				CHECK(left.disclosures.front().cards == batch.front().cards);
				CHECK(right.disclosures.back().cards == batch.back().cards);
			}
			CHECK_FALSE(update.second.pending.value().has_value());
			CHECK_FALSE(update.first.actions.has_value());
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
	observe(current, checked_status(replay.initialize()));
	CHECK_FALSE(live.initialize().has_value());
	const auto initial = live.snapshot().value();
	const auto start = [&](const flow::PlayerAction& input, const flow::DuelAction& authority, const Status expected = Status::IDLE)
	{
		const auto actor = current.first.view.turn_player;
		const auto& update = actor == first ? current.first : current.second;
		CHECK_FALSE(live.reconnect(domain::opponent_of(actor)).value().actions);
		current = live.start(actor, update.actions->id, input).value();
		REQUIRE(current.first.status == expected);
		observe(current, checked_status(replay.start(authority)));
	};
	const auto advance = [&](const std::optional<domain::Phase> phase)
	{
		const auto& update = current.first.view.turn_player == first ? current.first : current.second;
		start(test::choices<action::AdvancePhase>(update).at(0), flow::AdvancePhaseAction{phase});
	};
	advance(domain::Phase::STANDBY);
	advance(domain::Phase::MAIN_1);
	const auto activate = test::choices<action::Activate>(current.first).at(0);
	CHECK(activate.card.zone == domain::Zone::HAND);
	CHECK(activate.card.index == 0);
	CHECK(activate.effect.code == reveal);
	start(activate, flow::ActivateAction{initial.state.player_boards[0].selection_order.front(), {reveal, 0}}, Status::WAITING);
	current = live.reply(first, current.first.pending.value()->id, {0}).value();
	observe(current, checked_status(test::place_hand_spell(replay)));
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
	observe(current, checked_status(replay.reply(request.player, request.id, {0})));
	advance(domain::Phase::END);
	advance(std::nullopt);
	REQUIRE(current.second.view.turn_player == second);
	advance(domain::Phase::STANDBY);
	advance(domain::Phase::MAIN_1);
	const auto source = replay.snapshot()->state.player_boards[1].selection_order.front();
	constexpr auto column = domain::FieldColumn::C1;
	start(action::NormalSummon{{second, domain::Zone::HAND, {}, 0}, column, {}, domain::NormalSummonType::SUMMON}, flow::NormalSummonAction{source, column, {}, domain::NormalSummonType::SUMMON});
	advance(domain::Phase::BATTLE);
	const auto attack = test::choices<action::DeclareAttack>(current.second).at(0);
	CHECK(attack.attacker.player == second);
	CHECK_FALSE(attack.target);
	start(attack, flow::DeclareAttackAction{source, std::nullopt}, Status::FINISHED);
	CHECK_FALSE(current.second.actions.has_value());
	CHECK(live.snapshot().value().random_sequence == replay.snapshot().value().random_sequence);
	const auto finished = live.snapshot().value();
	CHECK(live.restore(initial).value().first.status == Status::IDLE);
	CHECK(live.restore(finished).value().second.status == Status::FINISHED);
	CHECK(live.reconnect(first).value().view.outcome.value().winner == second);
}

TEST_CASE("service::MatchDriver 关闭原会话后从开局及空闲检查点重放到终局")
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
		service::MatchDriver match{20, cards, config, record};
		REQUIRE(match.initialize().value().first.status == Status::IDLE);
		const auto play = [&](const domain::Player player, const flow::PlayerAction& input)
		{
			const auto id = match.reconnect(player).value().actions->id;
			return match.start(player, id, input).value();
		};
		play(first, action::AdvancePhase{domain::Phase::STANDBY});
		play(first, action::AdvancePhase{domain::Phase::MAIN_1});
		checkpoint = {record.steps.size() - 1, match.snapshot().value()};
		const auto placement = play(first, action::Activate{{first, domain::Zone::HAND, {}, 1}, {reveal, 0}}).first.pending.value().value();
		const auto prompt = match.reply(first, placement.id, {3}).value().first.pending.value().value();
		const auto count = record.steps.size();
		CHECK_FALSE(match.restore(checkpoint.snapshot).has_value());
		CHECK_FALSE(match.reply(second, prompt.id, {0}).has_value());
		CHECK_FALSE(match.reply(first, prompt.id, {}).has_value());
		CHECK(match.reconnect(first).value().pending.value().value().id == prompt.id);
		CHECK(record.steps.size() == count);
		REQUIRE(match.reply(first, prompt.id, {2}).value().first.status == Status::IDLE);
		play(first, action::AdvancePhase{domain::Phase::END});
		play(first, action::AdvancePhase{std::nullopt});
		play(second, action::AdvancePhase{domain::Phase::STANDBY});
		play(second, action::AdvancePhase{domain::Phase::MAIN_1});
		play(second, action::NormalSummon{{second, domain::Zone::HAND, {}, 0}, domain::FieldColumn::C3, {}, domain::NormalSummonType::SUMMON});
		play(second, action::AdvancePhase{domain::Phase::BATTLE});
		REQUIRE(play(second, action::DeclareAttack{{second, domain::Zone::MONSTER, domain::FieldColumn::C3, {}}, std::nullopt}).second.status == Status::FINISHED);
		final = match.snapshot().value();
	}
	REQUIRE(record.steps.size() == 13);
	CHECK(record.fingerprint == cards.fingerprint());
	CHECK(record.config.seed == config.seed);
	CHECK(std::get<Record::Reply>(record.steps.at(4).input).indices == service::MatchDriver::indices_type{3});
	const auto& reply = std::get<Record::Reply>(record.steps.at(5).input);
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
		record.steps.resize(5);
		auto replay = Replay::run(22, cards, record).value();
		const auto pending = replay->pending().value();
		CHECK(pending.id.session == 22);
		CHECK(checked_status(replay->reply(first, pending.id, {2})) == Status::IDLE);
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

TEST_CASE("service::MatchDriver 连续等待逐次转交应答权,重连保持同一问题")
{
	using Request = flow::PlayerDecisionView;
	constexpr auto defender = domain::Player::FIRST;
	constexpr auto attacker = domain::Player::SECOND;
	constexpr domain::CardCode cry{87025064}, dragon{89631139};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{cry, dragon}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, dragon);
	}
	service::MatchDriver match{5, cards, config};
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
	const auto attack = match.reconnect(attacker).value();
	auto current = match.start(attacker, attack.actions->id, test::choices<action::DeclareAttack>(attack).at(0)).value();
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
	answer.operator()<Request::FieldLocationDecision>(defender);
	answer.operator()<Request::MonsterPositionDecision>(defender);
	answer.operator()<Request::AttackReplayDecision>(attacker);
	CHECK(current.first.status == Status::IDLE);
	CHECK(current.second.status == Status::IDLE);
	CHECK_FALSE(current.first.pending.value().has_value());
	CHECK_FALSE(current.second.pending.value().has_value());
	CHECK(match.reconnect(attacker).value().actions.has_value());
}

TEST_CASE("service::MatchDriver 重连保留双方已知身份,恢复成功才清空记忆")
{
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode moon{14087893}, monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, moon}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}
	flow::DuelSession baseline{6, cards, config};
	REQUIRE(checked_status(baseline.initialize()) == Status::IDLE);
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
	service::MatchDriver match{7, cards, config};
	const auto visible = [](const service::PlayerUpdate& update) -> std::optional<domain::CardCode>
	{
		const auto slot = std::ranges::find_if(
			update.view.field,
			[](const flow::PlayerView::FieldSlot& entry) noexcept -> bool
			{
				return entry.player == second && entry.zone == domain::Zone::MONSTER && entry.column == domain::FieldColumn::C3;
			}
		);
		REQUIRE(slot != update.view.field.end());
		return slot->card.value().code;
	};
	const auto initial = match.restore(setup).value();
	CHECK(visible(initial.first) == monster);
	CHECK(visible(initial.second) == monster);
	const auto activate = match.reconnect(first).value().actions.value();
	const auto placement = match.start(first, activate.id, activate.activations.at(0)).value();
	const auto waiting = match.reply(first, placement.first.pending.value().value().id, {0}).value();
	const auto covered = match.reply(first, waiting.first.pending.value().value().id, {0}).value();
	REQUIRE(covered.first.status == Status::IDLE);
	CHECK(visible(covered.first) == monster);
	CHECK(visible(covered.second) == monster);
	const auto snapshot = match.snapshot().value();
	const auto advance = match.reconnect(first).value().actions.value();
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
	CHECK(match.reconnect(first).value().actions.value() == advance);
	CHECK(visible(match.reconnect(first).value()) == monster);
	CHECK(visible(match.reconnect(second).value()) == monster);
	REQUIRE(match.start(first, advance.id, action::AdvancePhase{domain::Phase::END}).has_value());
	const auto restored = match.restore(snapshot).value();
	CHECK_FALSE(visible(restored.first).has_value());
	// 恢复快照会清空历史记忆,控制者仍可查看自己场上的盖卡
	CHECK(visible(restored.second) == monster);
}

TEST_CASE("service::MatchDriver 入口拒绝、规则执行失败和选发重连")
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
	service::MatchDriver match{8, cards, config, record};
	REQUIRE(match.initialize().has_value());
	auto setup = match.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	SUBCASE("已发动后失败,权威端取得诊断及双方实际局面")
	{
		REQUIRE(match.restore(setup).has_value());
		const auto activate = match.reconnect(player).value().actions.value();
		CHECK_FALSE(match.start(player, activate.id, action::Activate{{player, domain::Zone::HAND, {}, 99}, {broken, 0}}).has_value());
		const auto placement = match.start(player, activate.id, activate.activations.at(0)).value();
		const auto failed = match.reply(player, placement.first.pending.value().value().id, {0}).value();
		CHECK(failed.execution_error.value().reason == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(failed.first.status == Status::IDLE);
		CHECK(failed.second.status == Status::IDLE);
		CHECK_FALSE(match.start(player, activate.id, activate.activations.at(0)).has_value());
		CHECK(match.snapshot().has_value());
		REQUIRE(record.steps.size() == 4);
		CHECK(record.steps.back().check.error == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(flow::MatchReplay::run(34, cards, record).value()->hash() == match.hash());
		record.steps.back().check.error.reset();
		CHECK(flow::MatchReplay::run(35, cards, record).error().reason == flow::MatchReplay::Mismatch::EXECUTION_ERROR);
	}
	SUBCASE("选发换线后沿用原候选和编号,只记录已接受的有序答复")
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
		const auto activate = match.reconnect(player).value().actions.value();
		const auto placement = match.start(player, activate.id, activate.activations.at(0)).value();
		const auto update = match.reply(player, placement.first.pending.value().value().id, {0}).value();
		CHECK_FALSE(update.execution_error.has_value());
		REQUIRE(update.first.status == Status::WAITING);
		using Order = flow::PlayerDecisionView::TriggerOrderDecision;
		const auto& prompt = update.first.pending.value().value();
		const auto& order = std::get<Order>(prompt.payload);
		REQUIRE(order.optional);
		REQUIRE(order.candidates.size() == 2);
		CHECK_FALSE(update.second.pending.value().has_value());
		CHECK_FALSE(match.snapshot().has_value());
		const auto steps = record.steps.size();
		CHECK_FALSE(match.reply(player, prompt.id, {1, 1}).has_value());
		CHECK(record.steps.size() == steps);
		const auto resumed = match.reconnect(player).value().pending.value().value();
		CHECK(resumed.id == prompt.id);
		CHECK(std::get<Order>(resumed.payload).candidates == order.candidates);
		const auto result = match.reply(player, resumed.id, {1, 0}).value();
		REQUIRE(result.first.status == Status::IDLE);
		CHECK(result.first.view.life_points[0] == config.life_points + 1001);
		REQUIRE(record.steps.size() == steps + 1);
		CHECK(std::get<flow::MatchRecord::Reply>(record.steps.back().input).indices == service::MatchDriver::indices_type{1, 0});
		CHECK(flow::MatchReplay::run(36, cards, record).value()->hash() == match.hash());
	}
}
