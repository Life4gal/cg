#include "host.hpp"

#include <iostream>
#include <thread>

#include <nlohmann/json.hpp>

namespace
{
	[[nodiscard]] auto configuration(const std::string& line) -> cg::host::Config
	{
		const auto input = nlohmann::json::parse(line);
		const auto& player = input.at("player");
		const auto& port = input.at("port");
		if ((player != "first" && player != "second") || !port.is_number_unsigned() || port == 0 || port > UINT16_MAX ||
		    !input.at("session").is_number_unsigned())
		{
			throw std::invalid_argument{"invalid seat"};
		}
		cg::host::Config config
		{
				.port = port.get<std::uint16_t>(),
				.session = input.at("session").get<cg::protocol::session_type>(),
				.player = player == "first" ? cg::domain::Player::FIRST : cg::domain::Player::SECOND,
				.ticket = input.at("ticket").get<std::string>(),
				.origin = input.at("origin").get<std::string>(),
				.token = input.at("token").get<std::string>(),
		};
		if (config.ticket.empty() || config.ticket.size() > cg::protocol::max_ticket_bytes || config.token.empty() || config.origin.empty())
		{
			throw std::invalid_argument{"invalid binding"};
		}
		return config;
	}
}

auto main() -> int
{
	try
	{
		std::string line;
		std::getline(std::cin, line);
		boost::asio::io_context context;
		cg::host::Host host{context, configuration(line)};
		host.start();
		const std::jthread worker{[&] { context.run(); }};
		while (std::getline(std::cin, line) && line != "stop") {}
		context.stop();
		return 0;
	}
	catch (const std::exception&)
	{
		std::cerr << "Client host startup failed\n";
		return 1;
	}
}
