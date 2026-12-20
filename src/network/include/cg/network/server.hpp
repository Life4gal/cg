#pragma once

#include <array>
#include <chrono>
#include <memory>
#include <stop_token>
#include <string>

#include <cg/protocol/message.hpp>

#include <cg/service/match_room.hpp>

namespace cg::network
{
	class ServerConfig
	{
	public:
		using port_type = std::uint16_t;
		using size_type = std::size_t;
		using duration_type = std::chrono::milliseconds;

		// 每连接发送积压限制
		constexpr static auto max_pending_send_count = 2uz * 1024 * 1024;
		// 握手及绑定期限
		constexpr static auto max_handshake_wait_time = std::chrono::seconds{10};
		// 写入及确认期限
		constexpr static auto max_delivery_wait_time = std::chrono::seconds{30};
		// 断线保留期
		constexpr static auto max_reconnect_wait_time = std::chrono::seconds{300};
		// 终局保留期
		constexpr static auto max_finished_wait_time = std::chrono::seconds{120};

		// 首版仅监听本机回环地址,0由系统选择空闲端口
		port_type port{0};
		service::DeliveryLimits delivery;
		size_type write_bytes{max_pending_send_count};
		duration_type handshake_timeout{max_handshake_wait_time};
		duration_type delivery_timeout{max_delivery_wait_time};
		duration_type reconnect_timeout{max_reconnect_wait_time};
		duration_type finished_timeout{max_finished_wait_time};
	};

	// 启动前登记对局及两席凭据,运行时由服务端独占房间
	class Server
	{
		class State;

	public:
		using port_type = ServerConfig::port_type;
		using session_type = service::MatchRoom::session_type;
		using ticket_type = protocol::ticket_type;
		using tickets_type = std::array<ticket_type, 2>;
		using errors_type = service::MatchRoom::errors_type;

		constexpr static ticket_type::size_type max_ticket_bytes = protocol::max_ticket_bytes;

		enum class Error : std::uint8_t
		{
			INVALID_SERVER_LIMITS,
			CANNOT_REGISTER_ROOM,
			INVALID_SEAT_TICKETS,
			SERVER_ALREADY_STARTED,
			SERVER_NOT_STARTED,
			LISTEN_FAILED,
		};

		using result_type = std::expected<void, Error>;

	private:
		std::unique_ptr<State> state_;

		[[nodiscard]] auto get_state() noexcept -> State&;

	public:
		explicit Server() noexcept;

		Server(const Server&) noexcept = delete;
		auto operator=(Server&) noexcept -> Server& = delete;
		Server(Server&&) noexcept; // = default;
		auto operator=(Server&&) noexcept -> Server&; // = default;

		~Server();

		auto setup(const ServerConfig& config) noexcept -> result_type;

		[[nodiscard]] auto port() const noexcept -> port_type;
		auto add_room(session_type session, tickets_type tickets, const content::CardSet& cards, const flow::DuelConfig& config) noexcept -> result_type;

		// 单次运行,可从其他线程请求停止,关闭各局后返回
		auto run(std::stop_token token = {}) noexcept -> result_type;
		auto stop() noexcept -> result_type;

		// run返回后由权威端取回,每局仅一次
		[[nodiscard]] auto take_record(session_type session) noexcept -> std::optional<flow::MatchRecord>;
		[[nodiscard]] auto take_errors(session_type session) noexcept -> errors_type;
	};
}
