#pragma once

#include <expected>
#include <string>
#include <variant>

#include <cg/network/server.hpp>

namespace cg::network::protocol
{
	using connection_type = service::MatchRoom::Connection;
	using session_type = Server::session_type;
	using sequence_type = connection_type::sequence_type;
	using identifier_type = std::uint64_t;
	using request_id_type = identifier_type;

	constexpr std::uint32_t version = 1;
	constexpr ServerConfig::size_type max_message_bytes = 1024uz * 1024;

	class Bind
	{
	public:
		session_type session;
		Server::ticket_type ticket;
	};

	class Acknowledge
	{
	public:
		sequence_type sequence;
	};

	class Expand
	{
	public:
		flow::CatalogAction action;
	};

	class Start
	{
	public:
		flow::CatalogId catalog;
		connection_type::index_type index;
	};

	class Reply
	{
	public:
		flow::DecisionId decision;
		connection_type::indices_type indices;
	};

	class Request
	{
	public:
		using payload_type = std::variant<Expand, Start, Reply>;

		request_id_type id;
		payload_type payload;
	};

	class Input : public std::variant<Bind, Acknowledge, Request>
	{
	public:
		using variant::variant;
	};

	[[nodiscard]] auto decode(std::string_view text) noexcept -> std::expected<Input, std::string_view>;

	[[nodiscard]] auto bound(session_type session, domain::Player player, const service::PlayerSynchronization& state) noexcept -> std::string;
	[[nodiscard]] auto update(session_type session, const service::PlayerMessage& message) noexcept -> std::string;
	[[nodiscard]] auto synchronize(session_type session, const service::PlayerSynchronization& state) noexcept -> std::string;
	[[nodiscard]] auto options(request_id_type request, const std::optional<flow::PlayerActionView>& view) noexcept -> std::string;
	[[nodiscard]] auto result(request_id_type request, const connection_type::result_type<>& outcome) noexcept -> std::string;
	[[nodiscard]] auto error(std::string_view reason) noexcept -> std::string;
	[[nodiscard]] auto closed() noexcept -> std::string;
}
