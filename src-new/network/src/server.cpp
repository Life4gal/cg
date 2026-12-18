#include <cg/network/server.hpp>

#include <atomic>
#include <map>
#include <ranges>
#include <thread>

#include <cg/network/room_runtime.hpp>
#include <cg/network/websocket_connection.hpp>

#include <boost/asio/post.hpp>

namespace cg::network
{
	namespace asio = boost::asio;
	using asio::ip::tcp;

	class Server::State
	{
	public:
		enum class Status : std::uint8_t
		{
			READY,
			RUNNING,
			STOPPING,
			STOPPED,
		};

		using rooms_type = std::map<session_type, std::unique_ptr<RoomRuntime>>;

		ServerConfig config;
		asio::io_context context;
		asio::strand<asio::io_context::executor_type> serial;
		tcp::acceptor listener;
		const port_type port;
		// 运行期间只读,连接借用的房间和配置覆盖所有异步回调
		rooms_type rooms;
		std::atomic<Status> status;

		explicit State(const ServerConfig& settings) noexcept(false)
			: config{settings},
			  serial{asio::make_strand(context)},
			  listener{serial, {asio::ip::address_v4::loopback(), config.port}, false},
			  port{listener.local_endpoint().port()},
			  status{Status::READY} {}

		[[nodiscard]] auto find(const session_type session) const noexcept -> RoomRuntime*
		{
			const auto found = rooms.find(session);
			return found == rooms.end() ? nullptr : found->second.get();
		}

		auto accept() noexcept -> void
		{
			listener.async_accept(
				asio::make_strand(context),
				[this](const boost::system::error_code& error, tcp::socket socket) noexcept -> void
				{
					if (!listener.is_open())
					{
						return;
					}

					if (!error)
					{
						const auto lookup = [this](const session_type session) noexcept -> RoomRuntime*
						{
							return find(session);
						};

						std::make_shared<WebSocketConnection>(std::move(socket), config, lookup)->start();
					}

					accept();
				}
			);
		}
	};

	auto Server::get_state() noexcept -> State&
	{
		// 抑制const
		std::ignore = this;

		return *state_;
	}

	Server::Server() noexcept
		: state_{nullptr} {}

	Server::Server(Server&&) noexcept = default;

	auto Server::operator=(Server&&) noexcept -> Server& = default;

	Server::~Server() = default;

	auto Server::setup(const ServerConfig& config) noexcept -> result_type
	{
		if (
			!config.delivery.messages ||
			!config.delivery.bytes ||
			!config.write_bytes ||
			config.handshake_timeout.count() <= 0 ||
			config.delivery_timeout.count() <= 0 ||
			config.reconnect_timeout.count() <= 0 ||
			config.finished_timeout.count() <= 0
		)
		{
			return std::unexpected{Error::INVALID_SERVER_LIMITS};
		}

		if (state_ && state_->status != State::Status::STOPPED)
		{
			return std::unexpected{Error::SERVER_ALREADY_STARTED};
		}

		try
		{
			state_ = std::make_unique<State>(config);
		}
		catch (const boost::system::system_error&)
		{
			return std::unexpected{Error::LISTEN_FAILED};
		}

		return {};
	}

	auto Server::port() const noexcept -> port_type
	{
		return state_ ? state_->port : 0;
	}

	auto Server::add_room(const session_type session, tickets_type tickets, const content::CardSet& cards, const flow::DuelConfig& config) noexcept -> result_type
	{
		if (!state_)
		{
			return std::unexpected{Error::SERVER_NOT_STARTED};
		}

		auto& state = get_state();

		if (state.status != State::Status::READY || state.find(session))
		{
			return std::unexpected{Error::CANNOT_REGISTER_ROOM};
		}

		if (
			tickets[0] == tickets[1] ||
			tickets[0].empty() ||
			tickets[1].empty() ||
			tickets[0].size() > max_ticket_bytes ||
			tickets[1].size() > max_ticket_bytes
		)
		{
			return std::unexpected{Error::INVALID_SEAT_TICKETS};
		}

		state.rooms.emplace(session, std::make_unique<RoomRuntime>(state.context, state.config, session, std::move(tickets), cards, config));
		return {};
	}

	auto Server::run(const std::stop_token token) noexcept -> result_type
	{
		if (!state_)
		{
			return std::unexpected{Error::SERVER_NOT_STARTED};
		}

		auto& state = get_state();

		if (auto expected = State::Status::READY;
			!state.status.compare_exchange_strong(expected, State::Status::RUNNING))
		{
			return std::unexpected{Error::SERVER_ALREADY_STARTED};
		}

		// 启动前已经请求停止时,注册回调会立即投递关闭操作
		const std::stop_callback on_stop{token, [this] noexcept -> void
		{
			std::ignore = stop();
		}};
		state.accept();
		std::jthread worker
		{
				[this] noexcept -> void
				{
					state_->context.run();
				}
		};
		state.context.run();
		worker.join();
		state.status = State::Status::STOPPED;

		return {};
	}

	// ReSharper disable once CppMemberFunctionMayBeConst
	auto Server::stop() noexcept -> result_type
	{
		if (!state_)
		{
			return std::unexpected{Error::SERVER_NOT_STARTED};
		}

		auto& state = get_state();

		if (auto expected = State::Status::RUNNING;
			!state.status.compare_exchange_strong(expected, State::Status::STOPPING))
		{
			return std::unexpected{Error::SERVER_NOT_STARTED};
		}

		asio::post(
			state.serial,
			[this] noexcept -> void
			{
				boost::system::error_code ignored;
				state_->listener.close(ignored);

				for (const auto& room: state_->rooms | std::views::values)
				{
					room->close();
				}
			}
		);

		return {};
	}

	auto Server::take_record(const session_type session) noexcept -> std::optional<flow::MatchRecord>
	{
		if (!state_)
		{
			return std::nullopt;
		}

		const auto& state = get_state();

		auto* room = state.status == State::Status::STOPPED ? state.find(session) : nullptr;
		return room ? room->take_record() : std::nullopt;
	}

	auto Server::take_errors(const session_type session) noexcept -> errors_type
	{
		if (!state_)
		{
			return {};
		}

		const auto& state = get_state();

		auto* room = state.status == State::Status::STOPPED ? state.find(session) : nullptr;
		return room ? room->take_errors() : errors_type{};
	}
}
