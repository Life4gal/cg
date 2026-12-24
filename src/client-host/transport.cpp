#include "host.hpp"

#include <chrono>
#include <deque>
#include <print>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

namespace cg::host
{
	namespace asio = boost::asio;
	namespace beast = boost::beast;
	namespace http = beast::http;
	namespace websocket = beast::websocket;
	using asio::ip::tcp;
	using asio::use_awaitable;
	using namespace std::chrono_literals;

	namespace
	{
		auto finished(const std::exception_ptr& error) noexcept(false) -> void
		{
			if (error)
			{
				std::rethrow_exception(error);
			}
		}
	}

	class Socket : public std::enable_shared_from_this<Socket>
	{
	public:
		using stream_type = websocket::stream<tcp::socket>;
		using timer_type = asio::steady_timer;

	private:
		stream_type stream_;
		timer_type handshake_;
		std::deque<std::string> writes_;
		std::size_t bytes_{};

		auto write() noexcept -> void
		{
			stream_.async_write(
				asio::buffer(writes_.front()),
				[self = shared_from_this()](const boost::system::error_code& error, std::size_t) noexcept -> void
				{
					if (error)
					{
						self->stop();
						return;
					}

					self->bytes_ -= self->writes_.front().size();
					self->writes_.pop_front();
					if (!self->writes_.empty() && self->stream_.next_layer().is_open())
					{
						self->write();
					}
				}
			);
		}

	public:
		explicit Socket(tcp::socket socket) noexcept
			: stream_{std::move(socket)},
			  handshake_{stream_.get_executor()} {}

		auto begin(const beast::role_type role) noexcept -> void
		{
			stream_.text(true);
			stream_.read_message_max(role == beast::role_type::client ? protocol::max_message_bytes : 64uz * 1024);
			stream_.set_option(websocket::stream_base::timeout::suggested(role));

			handshake_.expires_after(10s);
			handshake_.async_wait(
				[self = shared_from_this()](const boost::system::error_code& error) noexcept -> void
				{
					if (!error)
					{
						self->stop();
					}
				}
			);
		}

		[[nodiscard]] auto accept(const std::string& origin) noexcept -> asio::awaitable<bool>
		{
			beast::flat_buffer buffer;
			http::request<http::empty_body> request;
			co_await http::async_read(stream_.next_layer(), buffer, request, use_awaitable);

			if (request.target() != "/seat" || request[http::field::origin] != origin || !websocket::is_upgrade(request))
			{
				co_return false;
			}

			co_await stream_.async_accept(request, use_awaitable);
			co_return true;
		}

		[[nodiscard]] auto connect(const std::uint16_t port) noexcept -> asio::awaitable<void>
		{
			const tcp::endpoint endpoint{asio::ip::address_v4::loopback(), port};
			co_await stream_.next_layer().async_connect(endpoint, use_awaitable);

			const auto address = "127.0.0.1:" + std::to_string(port);
			co_await stream_.async_handshake(address, "/duel", use_awaitable);
		}

		[[nodiscard]] auto read() noexcept(false) -> asio::awaitable<std::string>
		{
			beast::flat_buffer buffer;
			co_await stream_.async_read(buffer, use_awaitable);

			handshake_.cancel();
			if (!stream_.got_text())
			{
				throw boost::system::system_error{asio::error::invalid_argument};
			}

			co_return beast::buffers_to_string(buffer.data());
		}

		auto send(std::string text) noexcept -> void
		{
			// 本机画面可同时包含局面、六类候选和召唤草稿,慢读者通过重新绑定恢复
			if (bytes_ + text.size() > 16 * protocol::max_message_bytes)
			{
				stop();
				return;
			}

			bytes_ += text.size();
			writes_.push_back(std::move(text));
			if (writes_.size() == 1)
			{
				write();
			}
		}

		auto stop() noexcept(false) -> void
		{
			boost::system::error_code ignored;

			handshake_.cancel();
			stream_.next_layer().close(ignored);
		}
	};

	auto Host::listen(tcp::acceptor acceptor) noexcept -> task_type
	{
		for (;;)
		{
			auto socket = co_await acceptor.async_accept(use_awaitable);

			asio::co_spawn(context_.get(), page(std::move(socket)), finished);
		}
	}

	auto Host::page(socket_type socket) noexcept -> task_type
	{
		const auto peer = std::make_shared<Socket>(std::move(socket));

		try
		{
			peer->begin(beast::role_type::server);
			if (!co_await peer->accept(config_.origin))
			{
				peer->stop();
				co_return;
			}

			const auto binding = co_await peer->read();
			if (!authenticate(binding))
			{
				peer->stop();
				co_return;
			}

			if (page_)
			{
				page_->stop();
			}
			page_ = peer;
			std::ignore = session_.cancel();
			session_.reset_synchro_materials();

			if (link_ == Link::INITIAL)
			{
				link_ = Link::CONNECTING;
				asio::co_spawn(context_.get(), connect(), finished);
			}

			respond();
			while (page_ == peer)
			{
				const auto text = co_await peer->read();
				if (page_ == peer)
				{
					interact(text);
				}
			}
		}
		catch (const boost::system::system_error&)
		{
			peer->stop();
		}
		if (page_ == peer)
		{
			page_.reset();
		}
	}

	auto Host::connect() noexcept -> task_type
	{
		asio::steady_timer retry{context_.get()};

		while (link_ != Link::CLOSED)
		{
			server_ = std::make_shared<Socket>(tcp::socket{context_.get()});

			try
			{
				server_->begin(beast::role_type::client);
				co_await server_->connect(config_.port);

				send(protocol::Bind{.session = config_.session, .ticket = config_.ticket});
				while (link_ != Link::CLOSED)
				{
					const auto text = co_await server_->read();
					auto output = protocol::decode_output(text);
					if (!output)
					{
						throw std::runtime_error{"invalid server message"};
					}

					receive(*std::move(output));
				}
			}
			catch (const boost::system::system_error&)
			{
				link_ = Link::CONNECTING;
				notice_ = "正在重新连接对局…";
			}
			catch (const std::runtime_error& error)
			{
				link_ = Link::CLOSED;
				notice_ = error.what();
			}

			server_->stop();
			server_.reset();
			awaiting_ack_ = false;
			publish();
			if (link_ != Link::CLOSED)
			{
				retry.expires_after(500ms);
				co_await retry.async_wait(use_awaitable);
			}
		}
	}

	// ReSharper disable once CppMemberFunctionMayBeConst
	auto Host::send(const protocol::Input& input) noexcept(false) -> void
	{
		auto text = protocol::encode(input);
		if (!text)
		{
			throw std::runtime_error{"invalid client request"};
		}

		server_->send(*std::move(text));
	}

	auto Host::display(std::string text) const noexcept -> void
	{
		page_->send(std::move(text));
	}

	auto Host::start() noexcept(false) -> void
	{
		tcp::acceptor acceptor{context_.get(), {asio::ip::address_v4::loopback(), 0}};
		const auto port = acceptor.local_endpoint().port();

		asio::co_spawn(context_.get(), listen(std::move(acceptor)), finished);
		std::println(stdout, R"({{"port":{}}})", port);
		std::fflush(stdout);
	}
}
