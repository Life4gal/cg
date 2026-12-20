#pragma once

#include <cg/network/server.hpp>
#include <cg/network/protocol/message.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>

namespace cg::network
{
	class WebSocketConnection;

	// 所有席位切换、投递通知和期限检查在本局strand上进行
	class RoomRuntime
	{
	public:
		using session_type = Server::session_type;
		using ticket_type = Server::ticket_type;
		using tickets_type = Server::tickets_type;

		using connection_type = service::MatchRoom::Connection;
		using sequence_type = connection_type::sequence_type;
		using peer_type = std::shared_ptr<WebSocketConnection>;
		using timer_type = boost::asio::steady_timer;

	private:
		class Seat
		{
		public:
			peer_type peer;
			std::optional<connection_type> connection;
			sequence_type in_flight;
			bool synchronizing;
			timer_type timer;

			explicit Seat(const boost::asio::any_io_executor& executor)
				: in_flight{0},
				  synchronizing{false},
				  timer{executor} {}
		};

		boost::asio::strand<boost::asio::io_context::executor_type> serial_;

		const ServerConfig& config_;
		session_type session_;
		tickets_type tickets_;
		service::MatchRoom room_;
		std::array<Seat, 2> seats_;
		timer_type finished_;
		bool terminal_;
		std::optional<flow::MatchRecord> record_;

		[[nodiscard]] auto find(const peer_type& peer) noexcept -> Seat*;
		auto attach(const peer_type& peer, const ticket_type& ticket) noexcept -> void;
		auto detach(Seat& seat) noexcept -> void;
		auto finish() noexcept -> void;

		auto retain_terminal() noexcept -> void;
		auto send_next(Seat& seat) noexcept -> void;
		auto publish() noexcept -> void;
		auto acknowledge(Seat& seat, sequence_type sequence) noexcept -> void;
		auto submit(const Seat& seat, protocol::Request request) noexcept -> void;

	public:
		RoomRuntime(
			boost::asio::io_context& context,
			const ServerConfig& config,
			session_type session,
			tickets_type tickets,
			const content::CardSet& cards,
			const flow::DuelConfig& duel
		) noexcept;

		auto receive(peer_type peer, protocol::Input input) noexcept -> void;
		auto disconnect(peer_type peer) noexcept -> void;
		auto close() noexcept -> void;

		[[nodiscard]] auto take_record() noexcept -> std::optional<flow::MatchRecord>;
		[[nodiscard]] auto take_errors() noexcept -> Server::errors_type;
	};
}
