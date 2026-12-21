#include <array>
#include <barrier>
#include <future>

#include <cg/service/match_room.hpp>

#include "../support.hpp"
#include "../flow/session_checks.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using Room = service::MatchRoom;
	using Connection = Room::Connection;
	using Status = flow::SessionStatus;
	namespace action = flow::action;

	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode reveal{70500072}, monster{70500001}, broken{70500049};

	class Fixture
	{
	public:
		test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
		content::CardSet cards = environment.library.build(std::array{reveal, monster, broken}).value();
		flow::DuelConfig config;

		Fixture()
		{
			config.seed = 42;
			config.life_points = 1000;
			config.decks[0].assign(10, reveal);
			config.decks[1].assign(10, monster);
		}
	};

	[[nodiscard]] auto receive(const Connection& client, const domain::Player viewer, const Status status = Status::IDLE) -> service::PlayerUpdate
	{
		const auto message = client.next().value();
		REQUIRE(message != nullptr);
		REQUIRE(client.acknowledge(message->sequence).has_value());
		const auto& update = message->update;
		REQUIRE(update.view.viewer == viewer);
		REQUIRE(update.status == status);
		return update;
	}

	template<typename Action>
	auto play(const Connection& client, const std::size_t index = 0) -> void
	{
		const auto update = client.synchronize().value().current.value();
		const auto choices = test::choices<Action>(update);
		REQUIRE(client.start(update.actions->id, choices.at(index)).has_value());
	}
}

TEST_CASE("service::MatchRoom 双端对局在等待中换线,终局关闭后由权威记录重放")
{
	Fixture fixture;
	Room room{100, fixture.cards, fixture.config, true};
	CHECK_FALSE(room.connect(static_cast<domain::Player>(2)).has_value());
	auto left = room.connect(first).value();
	CHECK_FALSE(room.initialize().has_value());
	auto right = room.connect(second).value();
	REQUIRE(room.initialize().has_value());
	CHECK_FALSE(room.initialize().has_value());
	const auto synchronized = [&](const Status status = Status::IDLE)
	{
		const auto a = receive(left, first, status);
		const auto b = receive(right, second, status);
		CHECK(a.view.phase == b.view.phase);
		CHECK(a.view.turn_player == b.view.turn_player);
		CHECK(a.view.life_points == b.view.life_points);
		CHECK_FALSE(a.pending.value().has_value());
		CHECK_FALSE(b.pending.value().has_value());
		for (const auto* update: {&a, &b})
		{
			CHECK(update->view.disclosures.empty());
			CHECK(update->actions.has_value() == (status == Status::IDLE && update->view.turn_player == update->view.viewer));
			if (status == Status::FINISHED)
			{
				CHECK(update->view.outcome.value().winner == second);
			}
		}
		CHECK(left.next().value() == nullptr);
		CHECK(right.next().value() == nullptr);
	};
	synchronized();
	const auto original = left.synchronize().value().current->actions.value();
	CHECK_FALSE(right.synchronize().value().current->actions);
	const action::AdvancePhase standby{domain::Phase::STANDBY};
	CHECK_FALSE(right.start(original.id, standby));
	REQUIRE(left.start(original.id, standby));
	CHECK_FALSE(left.start(original.id, standby));
	synchronized();
	play<action::AdvancePhase>(left);
	synchronized();
	play<action::Activate>(left, 1);
	const auto placement = receive(left, first, Status::WAITING);
	CHECK_FALSE(receive(right, second, Status::WAITING).pending.value().has_value());
	REQUIRE(left.reply(placement.pending.value()->id, {0}).has_value());
	const auto waiting = receive(left, first, Status::WAITING);
	const auto opponent = receive(right, second, Status::WAITING);
	CHECK(waiting.view.disclosures.size() == 1);
	CHECK(opponent.view.disclosures.size() == 2);
	CHECK_FALSE(opponent.pending.value().has_value());
	const auto prompt = waiting.pending.value().value();
	CHECK(prompt.player == first);
	CHECK_FALSE(right.reply(prompt.id, {0}).has_value());
	CHECK_FALSE(left.reply(prompt.id, {}).has_value());
	CHECK(left.next().value() == nullptr);
	CHECK(right.next().value() == nullptr);

	const auto previous = left;
	left = room.connect(first).value();
	CHECK(std::holds_alternative<service::Disconnected>(previous.reply(prompt.id, {2}).error()));
	CHECK_FALSE(previous.disconnect().has_value());
	CHECK_FALSE(previous.next().has_value());
	CHECK_FALSE(previous.start(original.id, standby).has_value());
	CHECK(left.next().value() == nullptr);
	const auto current = left.synchronize().value().current.value();
	CHECK(current.status == Status::WAITING);
	CHECK_FALSE(current.actions.has_value());
	CHECK(current.view.disclosures.empty());
	CHECK(current.pending.value().value().id == prompt.id);
	REQUIRE(left.reply(prompt.id, {2}).has_value());
	CHECK_FALSE(left.reply(prompt.id, {2}).has_value());
	synchronized();
	for (const auto* actor: {&left, &right})
	{
		play<action::AdvancePhase>(*actor);
		synchronized();
		play<action::AdvancePhase>(*actor);
		synchronized();
	}
	const auto before = right.synchronize().value().current.value();
	REQUIRE(before.actions.has_value());
	CHECK(before.actions->normal_summon_remaining);
	CHECK(before.actions->normal_summons.size() == 6);
	const action::NormalSummon summon{{second, domain::Zone::HAND, {}, 0}, domain::FieldColumn::C3, {}, domain::NormalSummonType::SUMMON};
	REQUIRE(right.start(before.actions->id, summon));
	synchronized();
	play<action::AdvancePhase>(right);
	synchronized();
	play<action::DeclareAttack>(right);
	synchronized(Status::FINISHED);
	CHECK_FALSE(right.synchronize().value().current->actions.has_value());
	left = room.connect(first).value();
	CHECK(left.next().value() == nullptr);
	CHECK(left.synchronize().value().current.value().view.outcome.value().winner == second);
	CHECK(room.take_errors().empty());

	const auto record = room.close().value();
	CHECK_FALSE(room.close().has_value());
	CHECK_FALSE(left.next().has_value());
	CHECK_FALSE(right.next().has_value());
	CHECK_FALSE(room.connect(first).has_value());
	CHECK_FALSE(room.initialize().has_value());
	REQUIRE(record.steps.size() == 13);
	const auto replay = flow::MatchReplay::run(101, fixture.cards, record).value();
	CHECK(replay->hash() == record.steps.back().check.hash);
	CHECK(replay->snapshot().value().outcome.value().winner == second);
}

TEST_CASE("service::MatchRoom 并行两局隔离编号和消息,同一轮次仅推进一次")
{
	Fixture fixture;
	Room a{201, fixture.cards, fixture.config, true};
	Room b{202, fixture.cards, fixture.config};
	const auto left_a = a.connect(first).value();
	const auto right_a = a.connect(second).value();
	const auto left_b = b.connect(first).value();
	const auto right_b = b.connect(second).value();
	REQUIRE(a.initialize().has_value());
	REQUIRE(b.initialize().has_value());
	for (const auto* client: {&left_a, &left_b})
	{
		CHECK(receive(*client, first).view.phase == domain::Phase::DRAW);
	}
	const auto id_a = left_a.synchronize().value().current->actions->id;
	const auto id_b = left_b.synchronize().value().current->actions->id;
	CHECK_FALSE(left_a.start(id_b, action::AdvancePhase{domain::Phase::STANDBY}).has_value());
	CHECK_FALSE(left_b.start(id_a, action::AdvancePhase{domain::Phase::STANDBY}).has_value());
	std::barrier gate{3};
	const auto advance = [&](const Connection client, const flow::ActionId id) -> bool
	{
		gate.arrive_and_wait();
		return client.start(id, action::AdvancePhase{domain::Phase::STANDBY}).has_value();
	};
	auto one = std::async(std::launch::async, advance, left_a, id_a);
	auto duplicate = std::async(std::launch::async, advance, left_a, id_a);
	auto other = std::async(std::launch::async, advance, left_b, id_b);
	CHECK(one.get() != duplicate.get());
	CHECK(other.get());
	for (const auto* client: {&right_a, &right_b})
	{
		CHECK(receive(*client, second).view.phase == domain::Phase::DRAW);
		CHECK(receive(*client, second).view.phase == domain::Phase::STANDBY);
	}
	for (const auto* client: {&left_a, &left_b})
	{
		CHECK(receive(*client, first).view.phase == domain::Phase::STANDBY);
		CHECK(client->next().value() == nullptr);
	}

	play<action::AdvancePhase>(left_a);
	CHECK(receive(left_a, first).view.phase == domain::Phase::MAIN_1);
	play<action::Activate>(left_a);
	const auto placement_a = receive(left_a, first, Status::WAITING);
	REQUIRE(left_a.reply(placement_a.pending.value()->id, {0}).has_value());
	CHECK(left_b.next().value() == nullptr);
	CHECK(right_b.next().value() == nullptr);
	play<action::AdvancePhase>(left_b);
	CHECK(receive(left_b, first).view.phase == domain::Phase::MAIN_1);
	play<action::Activate>(left_b);
	const auto placement_b = receive(left_b, first, Status::WAITING);
	REQUIRE(left_b.reply(placement_b.pending.value()->id, {0}).has_value());
	const auto live_a = a.connect(first).value();
	const auto live_b = b.connect(first).value();
	const auto prompt_a = receive(live_a, first, Status::WAITING);
	const auto prompt_b = receive(live_b, first, Status::WAITING);
	CHECK(prompt_a.view.disclosures.size() == 1);
	CHECK(live_a.next().value() == nullptr);
	const auto decision_a = prompt_a.pending.value().value().id;
	const auto decision_b = prompt_b.pending.value().value().id;
	CHECK(decision_a.sequence == decision_b.sequence);
	CHECK_FALSE(live_a.reply(decision_b, {0}).has_value());
	CHECK_FALSE(live_b.reply(decision_a, {0}).has_value());
	const auto record = a.close().value();
	CHECK(record.steps.size() == 5);
	CHECK_FALSE(live_a.reply(decision_a, {0}).has_value());
	CHECK_FALSE(right_a.next().has_value());
	REQUIRE(right_b.disconnect().has_value());
	REQUIRE(live_b.reply(decision_b, {0}).has_value());
	const auto rejoined = b.connect(second).value();
	CHECK(receive(rejoined, second).view.phase == domain::Phase::MAIN_1);
	CHECK(receive(rejoined, second, Status::WAITING).view.disclosures.empty());
	CHECK(receive(rejoined, second, Status::WAITING).view.disclosures.size() == 2);
	CHECK(receive(rejoined, second).view.disclosures.empty());
	CHECK(rejoined.next().value() == nullptr);
	CHECK_FALSE(b.close().has_value());
}

TEST_CASE("service::MatchRoom 入口拒绝只返回原因,执行失败同步双方并移交诊断")
{
	Fixture fixture;
	fixture.config.decks[0].assign(10, broken);
	const auto expired = [&]()
	{
		Room room{301, fixture.cards, fixture.config};
		const auto left = room.connect(first).value();
		const auto right = room.connect(second).value();
		REQUIRE(room.initialize().has_value());
		for (int i = 0; i < 3; ++i)
		{
			if (i > 0)
			{
				play<action::AdvancePhase>(left);
			}
			CHECK(receive(left, first).view.phase == receive(right, second).view.phase);
		}
		const auto options = left.synchronize().value().current->actions.value();
		auto forged = options.activations.at(0);
		forged.card.index = 99;
		const auto invalid = left.start(options.id, forged);
		CHECK(std::get<domain::RejectReason>(invalid.error()) == domain::RejectReason::INVALID_TARGET);
		CHECK(left.next().value() == nullptr);
		CHECK(right.next().value() == nullptr);
		CHECK(room.take_errors().empty());
		REQUIRE(left.start(options.id, options.activations.at(0)).has_value());
		const auto placement = receive(left, first, Status::WAITING);
		CHECK_FALSE(receive(right, second, Status::WAITING).pending.value().has_value());
		REQUIRE(left.reply(placement.pending.value()->id, {0}).has_value());
		CHECK(receive(left, first).view.phase == domain::Phase::MAIN_1);
		CHECK(receive(right, second).view.phase == domain::Phase::MAIN_1);
		const auto errors = room.take_errors();
		REQUIRE(errors.size() == 1);
		CHECK(errors.front().reason == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(room.take_errors().empty());
		return left;
	}();
	CHECK(std::holds_alternative<service::Disconnected>(expired.next().error()));
}

TEST_CASE("service::MatchRoom 换线重提未确认展示,拒绝跳号和旧连接确认")
{
	Fixture fixture;
	Room room{401, fixture.cards, fixture.config, true};
	const auto left = room.connect(first).value();
	const auto right = room.connect(second).value();
	CHECK_FALSE(left.synchronize().value().current.has_value());
	REQUIRE(room.initialize().has_value());
	REQUIRE(right.disconnect().has_value());
	for (int i = 0; i < 2; ++i)
	{
		std::ignore = receive(left, first);
		play<action::AdvancePhase>(left);
	}
	std::ignore = receive(left, first);
	play<action::Activate>(left);
	const auto placement = receive(left, first, Status::WAITING);
	REQUIRE(left.reply(placement.pending.value()->id, {0}).has_value());
	const auto original = left.next().value();
	REQUIRE(original != nullptr);
	CHECK(original->sequence == 5);
	CHECK(left.next().value() == original);
	const auto prompt = original->update.pending.value().value().id;
	const auto rejoined = room.connect(first).value();
	CHECK_FALSE(left.acknowledge(5).has_value());
	CHECK_FALSE(left.synchronize().has_value());
	CHECK_FALSE(rejoined.acknowledge(5).has_value());
	CHECK(rejoined.next().value() == original);
	CHECK_FALSE(rejoined.acknowledge(6).has_value());
	CHECK(std::get<service::DeliveryError>(rejoined.reply(prompt, {0}).error()) == service::DeliveryError::CATCHING_UP);
	const auto current = rejoined.synchronize().value();
	CHECK(current.acknowledged == 4);
	CHECK(current.sequence == 5);
	CHECK(current.current->view.disclosures.empty());
	CHECK(current.current->pending.value().value().id == prompt);
	REQUIRE(rejoined.acknowledge(5).has_value());
	CHECK(rejoined.acknowledge(5).has_value());
	CHECK(rejoined.acknowledge(4).has_value());
	REQUIRE(rejoined.reply(prompt, {0}).has_value());

	const auto late = room.connect(second).value();
	CHECK(late.synchronize().value().sequence == 6);
	for (Connection::sequence_type sequence = 1; sequence <= 4; ++sequence)
	{
		CHECK(late.next().value()->sequence == sequence);
		REQUIRE(late.acknowledge(sequence).has_value());
	}
	const auto waiting = receive(late, second, Status::WAITING);
	REQUIRE(waiting.view.disclosures.size() == 2);
	CHECK(waiting.view.disclosures[0].cards == waiting.view.disclosures[1].cards);
	CHECK_FALSE(waiting.pending.value().has_value());
	CHECK(receive(late, second).view.disclosures.empty());
	CHECK(room.close().value().steps.size() == 6);
	CHECK(original->update.view.disclosures.size() == 1);
}

TEST_CASE("service::MatchRoom 单席积压阻止推进,清理后仍可使用原轮次及待答")
{
	Fixture fixture;
	service::DeliveryLimits limits{};
	SUBCASE("条数上限")
	{
		limits.messages = 1;
	}
	SUBCASE("字节水位")
	{
		limits.bytes = 1;
	}
	Room room{402, fixture.cards, fixture.config, true, limits};
	const auto left = room.connect(first).value();
	const auto right = room.connect(second).value();
	REQUIRE(room.initialize().has_value());
	for (int step = 0; step < 3; ++step)
	{
		const auto update = receive(left, first);
		const auto id = update.actions->id;
		const flow::PlayerAction choice = step == 2 ? flow::PlayerAction{update.actions->activations.at(0)} : flow::PlayerAction{test::choices<action::AdvancePhase>(update).at(0)};
		CHECK(std::get<service::DeliveryError>(left.start(id, choice).error()) == service::DeliveryError::QUEUE_FULL);
		CHECK(left.next().value() == nullptr);
		std::ignore = receive(right, second);
		REQUIRE(left.start(id, choice).has_value());
	}
	for (const auto count: {0u, 2u})
	{
		const auto prompt = receive(left, first, Status::WAITING).pending.value().value().id;
		CHECK(std::get<service::DeliveryError>(left.reply(prompt, {0}).error()) == service::DeliveryError::QUEUE_FULL);
		CHECK(receive(right, second, Status::WAITING).view.disclosures.size() == count);
		REQUIRE(left.reply(prompt, {0}).has_value());
	}
	CHECK(room.close().value().steps.size() == 6);
}
