#pragma once

#include <deque>
#include <functional>

#include <cg/network/server.hpp>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/websocket/stream.hpp>

namespace cg::network
{
	class RoomRuntime;

	// 每条流使用独立strand,同时至多一读一写,写入完成前保留缓冲区
	class WebSocketConnection : public std::enable_shared_from_this<WebSocketConnection>
	{
	public:
		using executor_type = boost::asio::any_io_executor;
		using socket_type = boost::asio::ip::tcp::socket;
		using stream_type = boost::beast::websocket::stream<socket_type>;
		using buffer_type = boost::beast::flat_buffer;
		using timer_type = boost::asio::steady_timer;
		using size_type = ServerConfig::size_type;
		using lookup_type = std::function<RoomRuntime*(Server::session_type)>;

	private:
		executor_type executor_;
		stream_type stream_;
		buffer_type buffer_;
		timer_type handshake_;
		timer_type write_timer_;
		std::reference_wrapper<const ServerConfig> config_;
		lookup_type lookup_;
		RoomRuntime* room_;
		std::deque<std::string> writes_;
		size_type bytes_;
		bool closing_;
		bool stopped_;

		auto read() noexcept -> void;
		auto dispatch() noexcept -> void;
		auto enqueue(std::string text, bool last) noexcept -> void;
		auto write() noexcept -> void;
		auto close() noexcept -> void;
		auto shutdown() noexcept -> void;

	public:
		WebSocketConnection(socket_type socket, const ServerConfig& config, lookup_type lookup) noexcept;

		auto start() noexcept -> void;
		auto resume() noexcept -> void;
		auto send(std::string text, bool last = false) noexcept -> void;
		auto stop() noexcept -> void;
	};
}
