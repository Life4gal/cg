#pragma once

#include <expected>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <cg/service/player_message.hpp>

namespace cg::protocol
{
	using indices_type = std::vector<std::size_t>;
	using index_type = indices_type::value_type;
	using ticket_type = std::string;
	using session_type = flow::DecisionId::session_type;
	using sequence_type = service::PlayerMessage::sequence_type;
	using identifier_type = std::uint64_t;
	using request_id_type = identifier_type;

	constexpr std::uint32_t version = 5;
	constexpr std::size_t max_ticket_bytes = 256;
	constexpr std::size_t max_message_bytes = 1024uz * 1024;

	class Bind
	{
	public:
		session_type session;
		ticket_type ticket;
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
		flow::PlayerActionInput input;
	};

	class Reply
	{
	public:
		flow::DecisionId decision;
		indices_type indices;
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

	class Bound
	{
	public:
		session_type session;
		domain::Player player;
		sequence_type acknowledged;
		sequence_type sequence;
	};

	class Update
	{
	public:
		enum class Kind : std::uint8_t
		{
			UPDATE,
			SYNC,
		};

		Kind kind;
		session_type session;
		service::PlayerMessage message;
	};

	class Options
	{
	public:
		request_id_type request;
		std::optional<flow::PlayerActionView> view;
	};

	class Result
	{
	public:
		request_id_type request;
		std::expected<void, service::PlayerError> outcome;
	};

	class Error
	{
	public:
		std::string reason;
	};

	class Closed {};

	class Output : public std::variant<Bound, Update, Options, Result, Error, Closed>
	{
	public:
		using variant::variant;
	};

	// 客户端发送请求并读取本席消息
	[[nodiscard]] auto encode(const Input& input) noexcept -> std::expected<std::string, std::string_view>;
	[[nodiscard]] auto decode_output(std::string_view text) noexcept -> std::expected<Output, std::string_view>;

	// 服务端读取请求并按单席编码
	[[nodiscard]] auto decode(std::string_view text) noexcept -> std::expected<Input, std::string_view>;

	[[nodiscard]] auto bound(session_type session, domain::Player player, const service::PlayerSynchronization& state) noexcept -> std::string;
	[[nodiscard]] auto update(session_type session, const service::PlayerMessage& message) noexcept -> std::string;
	[[nodiscard]] auto synchronize(session_type session, const service::PlayerSynchronization& state) noexcept -> std::string;
	[[nodiscard]] auto options(request_id_type request, const std::optional<flow::PlayerActionView>& view) noexcept -> std::string;
	[[nodiscard]] auto result(request_id_type request, const std::expected<void, service::PlayerError>& outcome) noexcept -> std::string;
	[[nodiscard]] auto error(std::string_view reason) noexcept -> std::string;
	[[nodiscard]] auto closed() noexcept -> std::string;
}
