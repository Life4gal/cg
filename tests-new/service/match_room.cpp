#include <array>
#include <barrier>
#include <future>

#include <cg/service/match_room.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using Room = service::MatchRoom;
	using Connection = Room::Connection;
	using Status = flow::DuelSession::Status;
	using Action = flow::CatalogAction;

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
		auto update = client.receive().value().value();
		REQUIRE(update.view.viewer == viewer);
		REQUIRE(update.status == status);
		return update;
	}

	auto play(const Connection& client, const Action action, const std::size_t index = 0) -> void
	{
		const auto options = client.expand(action).value().value();
		REQUIRE(index < options.candidates.size());
		REQUIRE(client.start(options.id, index).has_value());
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
			if (status == Status::FINISHED)
			{
				CHECK(update->view.outcome.value().winner == second);
			}
		}
		CHECK_FALSE(left.receive().value().has_value());
		CHECK_FALSE(right.receive().value().has_value());
	};
	synchronized();
	const auto original = left.expand(Action::ADVANCE_PHASE).value().value();
	CHECK_FALSE(right.expand(Action::ADVANCE_PHASE).value().has_value());
	CHECK_FALSE(right.start(original.id, 0).has_value());
	REQUIRE(left.start(original.id, 0).has_value());
	CHECK_FALSE(left.start(original.id, 0).has_value());
	synchronized();
	play(left, Action::ADVANCE_PHASE);
	synchronized();
	play(left, Action::ACTIVATE, 1);
	const auto waiting = receive(left, first, Status::WAITING);
	const auto opponent = receive(right, second, Status::WAITING);
	CHECK(waiting.view.disclosures.size() == 1);
	CHECK(opponent.view.disclosures.size() == 2);
	CHECK_FALSE(opponent.pending.value().has_value());
	const auto prompt = waiting.pending.value().value();
	CHECK(prompt.player == first);
	CHECK_FALSE(right.reply(prompt.id, {0}).has_value());
	CHECK_FALSE(left.reply(prompt.id, {}).has_value());
	CHECK_FALSE(left.receive().value().has_value());
	CHECK_FALSE(right.receive().value().has_value());

	const auto previous = left;
	left = room.connect(first).value();
	CHECK(std::holds_alternative<Connection::Disconnected>(previous.reply(prompt.id, {2}).error()));
	CHECK_FALSE(previous.disconnect().has_value());
	CHECK_FALSE(previous.receive().has_value());
	CHECK_FALSE(previous.expand(Action::ADVANCE_PHASE).has_value());
	const auto current = receive(left, first, Status::WAITING);
	CHECK(current.view.disclosures.empty());
	CHECK(current.pending.value().value().id == prompt.id);
	REQUIRE(left.reply(prompt.id, {2}).has_value());
	CHECK_FALSE(left.reply(prompt.id, {2}).has_value());
	synchronized();
	for (const auto* actor: {&left, &right})
	{
		play(*actor, Action::ADVANCE_PHASE);
		synchronized();
		play(*actor, Action::ADVANCE_PHASE);
		synchronized();
	}
	play(right, Action::NORMAL_SUMMON, 2);
	synchronized();
	play(right, Action::ADVANCE_PHASE);
	synchronized();
	play(right, Action::DECLARE_ATTACK);
	synchronized(Status::FINISHED);
	CHECK_FALSE(right.expand(Action::ADVANCE_PHASE).value().has_value());
	left = room.connect(first).value();
	CHECK(receive(left, first, Status::FINISHED).view.outcome.value().winner == second);
	CHECK(room.take_errors().empty());

	const auto record = room.close().value();
	CHECK_FALSE(room.close().has_value());
	CHECK_FALSE(left.receive().has_value());
	CHECK_FALSE(right.receive().has_value());
	CHECK_FALSE(room.connect(first).has_value());
	CHECK_FALSE(room.initialize().has_value());
	REQUIRE(record.steps.size() == 12);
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
	const auto id_a = left_a.expand(Action::ADVANCE_PHASE).value().value().id;
	const auto id_b = left_b.expand(Action::ADVANCE_PHASE).value().value().id;
	CHECK_FALSE(left_a.start(id_b, 0).has_value());
	CHECK_FALSE(left_b.start(id_a, 0).has_value());
	std::barrier gate{3};
	const auto advance = [&](const Connection client, const flow::CatalogId id) -> bool
	{
		gate.arrive_and_wait();
		return client.start(id, 0).has_value();
	};
	auto one = std::async(std::launch::async, advance, left_a, id_a);
	auto duplicate = std::async(std::launch::async, advance, left_a, id_a);
	auto other = std::async(std::launch::async, advance, left_b, id_b);
	CHECK(one.get() != duplicate.get());
	CHECK(other.get());
	for (const auto* client: {&left_a, &right_a, &left_b, &right_b})
	{
		CHECK(client->receive().value().value().view.phase == domain::Phase::DRAW);
		CHECK(client->receive().value().value().view.phase == domain::Phase::STANDBY);
		CHECK_FALSE(client->receive().value().has_value());
	}

	play(left_a, Action::ADVANCE_PHASE);
	play(left_a, Action::ACTIVATE);
	CHECK_FALSE(left_b.receive().value().has_value());
	CHECK_FALSE(right_b.receive().value().has_value());
	play(left_b, Action::ADVANCE_PHASE);
	play(left_b, Action::ACTIVATE);
	const auto live_a = a.connect(first).value();
	const auto live_b = b.connect(first).value();
	const auto prompt_a = receive(live_a, first, Status::WAITING);
	const auto prompt_b = receive(live_b, first, Status::WAITING);
	CHECK(prompt_a.view.disclosures.empty());
	CHECK_FALSE(live_a.receive().value().has_value());
	const auto decision_a = prompt_a.pending.value().value().id;
	const auto decision_b = prompt_b.pending.value().value().id;
	CHECK(decision_a.sequence == decision_b.sequence);
	CHECK_FALSE(live_a.reply(decision_b, {0}).has_value());
	CHECK_FALSE(live_b.reply(decision_a, {0}).has_value());
	const auto record = a.close().value();
	CHECK(record.steps.size() == 4);
	CHECK_FALSE(live_a.reply(decision_a, {0}).has_value());
	CHECK_FALSE(right_a.receive().has_value());
	REQUIRE(right_b.disconnect().has_value());
	REQUIRE(live_b.reply(decision_b, {0}).has_value());
	const auto rejoined = b.connect(second).value();
	CHECK(receive(rejoined, second).view.disclosures.empty());
	CHECK_FALSE(rejoined.receive().value().has_value());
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
		play(left, Action::ADVANCE_PHASE);
		play(left, Action::ADVANCE_PHASE);
		for (int i = 0; i < 3; ++i)
		{
			REQUIRE(left.receive().value().has_value());
			REQUIRE(right.receive().value().has_value());
		}
		const auto options = left.expand(Action::ACTIVATE).value().value();
		const auto invalid = left.start(options.id, options.candidates.size());
		CHECK(std::get<domain::RejectReason>(invalid.error()) == domain::RejectReason::INVALID_TARGET);
		CHECK_FALSE(left.receive().value().has_value());
		CHECK_FALSE(right.receive().value().has_value());
		CHECK(room.take_errors().empty());
		REQUIRE(left.start(options.id, 0).has_value());
		CHECK(receive(left, first).view.phase == domain::Phase::MAIN_1);
		CHECK(receive(right, second).view.phase == domain::Phase::MAIN_1);
		const auto errors = room.take_errors();
		REQUIRE(errors.size() == 1);
		CHECK(errors.front().reason == domain::RejectReason::RESOLUTION_FAILED);
		CHECK(room.take_errors().empty());
		return left;
	}();
	CHECK(std::holds_alternative<Connection::Disconnected>(expired.receive().error()));
}
