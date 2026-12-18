#include <cg/network/websocket_connection.hpp>

#include <cg/network/room_runtime.hpp>

#include <boost/asio/post.hpp>
#include <boost/beast/core/buffers_to_string.hpp>
#include <boost/beast/websocket.hpp>

namespace cg::network
{
	namespace asio = boost::asio;

	auto WebSocketConnection::read() noexcept -> void
	{
		if (stopped_ || closing_)
		{
			return;
		}

		stream_.async_read(
			buffer_,
			[self = shared_from_this()](const boost::system::error_code& error, std::size_t) noexcept -> void
			{
				if (error || !self->stream_.got_text())
				{
					self->shutdown();
					return;
				}
				if (!self->stopped_ && !self->closing_)
				{
					self->dispatch();
				}
			}
		);
	}

	auto WebSocketConnection::dispatch() noexcept -> void
	{
		auto input = protocol::decode(boost::beast::buffers_to_string(buffer_.data()));
		buffer_.consume(buffer_.size());

		if (!input)
		{
			enqueue(protocol::error(input.error()), true);
			return;
		}

		if (const auto* bind = std::get_if<protocol::Bind>(&*input))
		{
			if (room_)
			{
				enqueue(protocol::error("already_bound"), true);
				return;
			}

			room_ = lookup_(bind->session);
			if (!room_)
			{
				enqueue(protocol::error("invalid_binding"), true);
				return;
			}

			handshake_.cancel();
		}
		if (!room_)
		{
			enqueue(protocol::error("binding_required"), true);
			return;
		}

		// 等待房间处理本条输入后再读下一条,限制跨strand积压
		room_->receive(shared_from_this(), *std::move(input));
	}

	auto WebSocketConnection::enqueue(std::string text, const bool last) noexcept -> void
	{
		if (stopped_ || closing_)
		{
			return;
		}

		if (text.size() > config_.get().write_bytes - bytes_)
		{
			shutdown();
			return;
		}

		closing_ = last;
		writes_.push_back(std::move(text));
		bytes_ += writes_.back().size();

		if (writes_.size() == 1)
		{
			write();
		}
	}

	auto WebSocketConnection::write() noexcept -> void
	{
		write_timer_.expires_after(config_.get().delivery_timeout);
		const auto expiry = write_timer_.expiry();
		write_timer_.async_wait(
			[self = shared_from_this(), expiry](const boost::system::error_code& error) noexcept -> void
			{
				if (!error && self->write_timer_.expiry() == expiry && !self->writes_.empty())
				{
					self->shutdown();
				}
			}
		);
		stream_.async_write(
			asio::buffer(writes_.front()),
			[self = shared_from_this()](const boost::system::error_code& error, std::size_t) noexcept -> void
			{
				self->write_timer_.cancel();
				if (error || self->stopped_)
				{
					self->shutdown();
					return;
				}

				self->bytes_ -= self->writes_.front().size();
				self->writes_.pop_front();

				if (!self->writes_.empty())
				{
					self->write();
				}
				else if (self->closing_)
				{
					self->close();
				}
			}
		);
	}

	// 最后一条通知写完后执行关闭握手,对端未响应时由定时器释放底层连接
	auto WebSocketConnection::close() noexcept -> void
	{
		handshake_.expires_after(config_.get().handshake_timeout);
		handshake_.async_wait(
			[self = shared_from_this()](const boost::system::error_code& error) noexcept -> void
			{
				if (!error)
				{
					self->shutdown();
				}
			}
		);
		stream_.async_close(
			boost::beast::websocket::close_code::normal,
			[self = shared_from_this()](const boost::system::error_code&) noexcept -> void
			{
				self->shutdown();
			}
		);
	}

	auto WebSocketConnection::shutdown() noexcept -> void
	{
		if (stopped_)
		{
			return;
		}

		stopped_ = true;
		handshake_.cancel();
		write_timer_.cancel();

		boost::system::error_code ignored;
		stream_.next_layer().close(ignored);
		if (room_)
		{
			room_->disconnect(shared_from_this());
		}
	}

	WebSocketConnection::WebSocketConnection(socket_type socket, const ServerConfig& config, lookup_type lookup) noexcept
		: executor_{socket.get_executor()},
		  stream_{std::move(socket)},
		  handshake_{executor_},
		  write_timer_{executor_},
		  config_{config},
		  lookup_{std::move(lookup)},
		  room_{nullptr},
		  bytes_{0},
		  closing_{false},
		  stopped_{false} {}

	auto WebSocketConnection::start() noexcept -> void
	{
		asio::post(
			executor_,
			[self = shared_from_this()] noexcept -> void
			{
				self->handshake_.expires_after(self->config_.get().handshake_timeout);
				self->handshake_.async_wait(
					[self](const boost::system::error_code& error) noexcept -> void
					{
						if (!error && !self->room_)
						{
							self->shutdown();
						}
					}
				);
				self->stream_.text(true);
				self->stream_.read_message_max(protocol::max_message_bytes);
				self->stream_.async_accept(
					[self](const boost::system::error_code& error) noexcept -> void
					{
						if (error)
						{
							self->shutdown();
							return;
						}
						self->read();
					}
				);
			}
		);
	}

	auto WebSocketConnection::resume() noexcept -> void
	{
		asio::post(
			executor_,
			[self = shared_from_this()] noexcept -> void
			{
				self->read();
			}
		);
	}

	auto WebSocketConnection::send(std::string text, const bool last) noexcept -> void
	{
		asio::post(
			executor_,
			[self = shared_from_this(), text = std::move(text), last]() mutable noexcept -> void
			{
				self->enqueue(std::move(text), last);
			}
		);
	}

	auto WebSocketConnection::stop() noexcept -> void
	{
		asio::post(
			executor_,
			[self = shared_from_this()] noexcept -> void
			{
				self->shutdown();
			}
		);
	}
}
