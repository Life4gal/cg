#include <cg/network/server.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using network::Server;
	using network::ServerConfig;
}

TEST_CASE("network::Server 监听失败后可以修正配置重试")
{
	Server first;
	REQUIRE(first.setup({}).has_value());
	REQUIRE(first.port() != 0);

	Server server;
	CHECK(server.port() == 0);
	CHECK(server.run() == std::unexpected{Server::Error::SERVER_NOT_STARTED});
	CHECK(server.stop() == std::unexpected{Server::Error::SERVER_NOT_STARTED});

	ServerConfig config;
	config.port = first.port();
	CHECK(server.setup(config) == std::unexpected{Server::Error::LISTEN_FAILED});
	CHECK(server.port() == 0);
	REQUIRE(server.setup({}).has_value());
	CHECK(server.port() != first.port());
}

TEST_CASE("network::Server 启动前已请求停止,仍关闭房间并移交一次记录")
{
	test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	constexpr domain::CardCode monster{70500001};
	const auto cards = environment.library.build(std::array{monster}).value();
	flow::DuelConfig duel{};
	duel.decks[0].assign(10, monster);
	duel.decks[1].assign(10, monster);

	Server server;
	REQUIRE(server.setup({}).has_value());
	REQUIRE(server.add_room(1, {"left", "right"}, cards, duel).has_value());
	CHECK_FALSE(server.take_record(1).has_value());
	CHECK(server.stop() == std::unexpected{Server::Error::SERVER_NOT_STARTED});

	std::stop_source source;
	source.request_stop();
	REQUIRE(server.run(source.get_token()).has_value());
	CHECK(server.run(source.get_token()) == std::unexpected{Server::Error::SERVER_ALREADY_STARTED});
	const auto record = server.take_record(1);
	REQUIRE(record.has_value());
	CHECK(record->steps.empty());
	CHECK_FALSE(server.take_record(1).has_value());
	CHECK_FALSE(server.take_record(2).has_value());
	CHECK(server.take_errors(2).empty());
}
