#include <cg/network/room_runtime.hpp>

#include <algorithm>

#include <cg/network/websocket_connection.hpp>

#include <boost/asio/post.hpp>

namespace cg::network
{
	namespace asio = boost::asio;

	auto RoomRuntime::find(const peer_type& peer) noexcept -> Seat*
	{
		const auto found = std::ranges::find(seats_, peer, &Seat::peer);
		if (found == seats_.end())
		{
			return nullptr;
		}

		return &*found;
	}

	auto RoomRuntime::attach(const peer_type& peer, const ticket_type& ticket) noexcept -> void
	{
		const auto found = std::ranges::find(tickets_, ticket);
		if (found == tickets_.end() || record_)
		{
			peer->send(protocol::error("invalid_binding"), true);
			return;
		}

		const auto index = static_cast<tickets_type::size_type>(found - tickets_.begin());
		const auto player = static_cast<domain::Player>(index);
		auto& seat = seats_[index];
		if (seat.peer)
		{
			seat.peer->stop();
		}

		seat.timer.cancel();
		seat.peer = peer;
		seat.connection = room_.connect(player).value();
		seat.in_flight = 0;
		const auto state = seat.connection->synchronize().value();
		seat.synchronizing = state.current.has_value();

		peer->send(protocol::bound(session_, player, state));
		if (seat.synchronizing)
		{
			send_next(seat);
		}
		else if (seats_[0].peer && seats_[1].peer)
		{
			if (!room_.initialize())
			{
				finish();
				return;
			}

			publish();
		}
	}

	auto RoomRuntime::detach(Seat& seat) noexcept -> void
	{
		std::ignore = seat.connection->disconnect();

		seat.connection.reset();
		seat.peer.reset();
		seat.in_flight = 0;
		seat.timer.cancel();

		if (!terminal_)
		{
			seat.timer.expires_after(config_.reconnect_timeout);
			const auto expiry = seat.timer.expiry();
			seat.timer.async_wait(
				[this, &seat, expiry](const boost::system::error_code& error) noexcept -> void
				{
					if (!error && !seat.peer && !terminal_ && seat.timer.expiry() == expiry)
					{
						finish();
					}
				}
			);
		}
	}

	auto RoomRuntime::finish() noexcept -> void
	{
		if (record_)
		{
			return;
		}
		finished_.cancel();

		for (auto& seat: seats_)
		{
			seat.timer.cancel();
			if (seat.peer)
			{
				seat.peer->send(protocol::closed(), true);
				seat.peer.reset();
				seat.connection.reset();
			}
		}

		record_ = room_.close();
	}

	auto RoomRuntime::retain_terminal() noexcept -> void
	{
		terminal_ = true;
		finished_.expires_after(config_.finished_timeout);
		finished_.async_wait(
			[this](const boost::system::error_code& error) noexcept -> void
			{
				if (!error)
				{
					finish();
				}
			}
		);
	}

	auto RoomRuntime::send_next(Seat& seat) noexcept -> void
	{
		if (!seat.peer || seat.in_flight != 0)
		{
			return;
		}
		const auto message = seat.connection->next().value();
		if (!message)
		{
			if (seat.synchronizing)
			{
				seat.peer->send(protocol::synchronize(session_, seat.connection->synchronize().value()));
				seat.synchronizing = false;
			}
			return;
		}

		if (message->update.status == flow::DuelSession::Status::FINISHED && !terminal_)
		{
			retain_terminal();
		}

		auto text = protocol::update(session_, *message);
		if (text.size() > protocol::max_message_bytes)
		{
			// 规则推进已经写入记录,同一更新重试也无法通过协议限制
			seat.peer->send(protocol::error("update_too_large"));
			finish();
			return;
		}

		seat.in_flight = message->sequence;
		seat.peer->send(std::move(text));
		seat.timer.expires_after(config_.delivery_timeout);
		seat.timer.async_wait(
			[this, &seat, peer = seat.peer, sequence = seat.in_flight](const boost::system::error_code& error) noexcept -> void
			{
				if (!error && seat.peer == peer && seat.in_flight == sequence)
				{
					peer->stop();
					detach(seat);
				}
			}
		);
	}

	auto RoomRuntime::publish() noexcept -> void
	{
		for (auto& seat: seats_)
		{
			send_next(seat);
		}
	}

	auto RoomRuntime::acknowledge(Seat& seat, const sequence_type sequence) noexcept -> void
	{
		if (!seat.connection->acknowledge(sequence))
		{
			seat.peer->send(protocol::error("invalid_ack"));
			return;
		}
		if (sequence == seat.in_flight && sequence != 0)
		{
			seat.timer.cancel();
			seat.in_flight = 0;
			send_next(seat);
		}
	}

	auto RoomRuntime::submit(const Seat& seat, protocol::Request request) noexcept -> void
	{
		const auto& client = *seat.connection;
		if (const auto* expand = std::get_if<protocol::Expand>(&request.payload))
		{
			if (const auto options = client.expand(expand->action))
			{
				auto text = protocol::options(request.id, *options);
				if (text.size() > protocol::max_message_bytes)
				{
					text = protocol::error("options_too_large");
				}
				seat.peer->send(std::move(text));
			}
			else
			{
				seat.peer->send(protocol::result(request.id, std::unexpected{options.error()}));
			}

			return;
		}

		connection_type::result_type<> result;
		if (const auto* start = std::get_if<protocol::Start>(&request.payload))
		{
			result = client.start(start->catalog, start->index);
		}
		else
		{
			auto& reply = std::get<protocol::Reply>(request.payload);
			result = client.reply(reply.decision, std::move(reply.indices));
		}

		seat.peer->send(protocol::result(request.id, result));
		if (result)
		{
			publish();
		}
	}

	RoomRuntime::RoomRuntime(
		asio::io_context& context,
		const ServerConfig& config,
		const session_type session,
		tickets_type tickets,
		const content::CardSet& cards,
		const flow::DuelConfig& duel
	) noexcept
		: serial_{asio::make_strand(context)},
		  config_{config},
		  session_{session},
		  tickets_{std::move(tickets)},
		  room_{session, cards, duel, true, config.delivery},
		  seats_{Seat{serial_}, Seat{serial_}},
		  finished_{serial_},
		  terminal_{false} {}

	auto RoomRuntime::receive(peer_type peer, protocol::Input input) noexcept -> void
	{
		asio::post(
			serial_,
			[this, peer = std::move(peer), input = std::move(input)]() mutable noexcept -> void
			{
				if (const auto* bind = std::get_if<protocol::Bind>(&input))
				{
					attach(peer, bind->ticket);
				}
				else if (auto* seat = find(peer))
				{
					if (const auto* ack = std::get_if<protocol::Acknowledge>(&input))
					{
						acknowledge(*seat, ack->sequence);
					}
					else
					{
						submit(*seat, std::get<protocol::Request>(std::move(input)));
					}
				}
				if (find(peer))
				{
					peer->resume();
				}
			}
		);
	}

	auto RoomRuntime::disconnect(peer_type peer) noexcept -> void
	{
		asio::post(
			serial_,
			[this, peer = std::move(peer)] noexcept -> void
			{
				if (auto* seat = find(peer))
				{
					detach(*seat);
				}
			}
		);
	}

	auto RoomRuntime::close() noexcept -> void
	{
		asio::post(
			serial_,
			[this] noexcept -> void
			{
				finish();
			}
		);
	}

	auto RoomRuntime::take_record() noexcept -> std::optional<flow::MatchRecord>
	{
		return std::exchange(record_, std::nullopt);
	}

	auto RoomRuntime::take_errors() noexcept -> Server::errors_type
	{
		return room_.take_errors();
	}
}
