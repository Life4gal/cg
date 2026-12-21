#pragma once

#include <functional>
#include <map>
#include <memory>

#include <cg/client/session.hpp>
#include <cg/protocol/message.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <nlohmann/json_fwd.hpp>

namespace cg::host
{
	class Config
	{
	public:
		std::uint16_t port;
		protocol::session_type session;
		domain::Player player;
		std::string ticket;
		std::string origin;
		std::string token;
	};

	class Socket;

	// 单席宿主的所有事件在同一个io_context线程内处理
	class Host
	{
	public:
		using io_context_type = boost::asio::io_context;
		using task_type = boost::asio::awaitable<void>;
		using socket_type = boost::asio::ip::tcp::socket;
		using request_type = protocol::request_id_type;
		using sequence_type = protocol::sequence_type;

		enum class Link : std::uint8_t
		{
			INITIAL,
			CONNECTING,
			SYNCING,
			READY,
			CLOSED,
		};

	private:
		Config config_;

		std::reference_wrapper<io_context_type> context_;
		client::Session session_;
		client::Timing timing_;
		std::shared_ptr<Socket> page_;
		std::shared_ptr<Socket> server_;
		Link link_;
		sequence_type sequence_;
		// 展示随原更新保留至页面确认,换线期间可能尚未收到对应补发
		bool showing_;
		bool awaiting_ack_;
		std::uint64_t frame_;
		request_type next_request_;
		std::map<request_type, flow::CatalogAction> queries_;
		std::vector<flow::PlayerActionView> catalogs_;
		std::optional<request_type> submission_;
		std::optional<client::Session::request_id_type> summon_request_;
		std::optional<domain::FieldColumn> placement_;
		std::string notice_;

		// 两条独立连接,页面刷新只替换已认证的页面
		[[nodiscard]] auto listen(boost::asio::ip::tcp::acceptor acceptor) noexcept -> task_type;
		[[nodiscard]] auto page(socket_type socket) noexcept -> task_type;
		[[nodiscard]] auto connect() noexcept -> task_type;
		auto send(const protocol::Input& input) noexcept(false) -> void;
		auto display(std::string text) const noexcept -> void;

		// 对局投递和提交
		auto receive(protocol::Output output) noexcept(false) -> void;
		auto apply(protocol::Update update) noexcept(false) -> void;
		auto acknowledge() noexcept(false) -> void;
		auto request_options() noexcept(false) -> void;
		auto submit(protocol::Request::payload_type input) noexcept(false) -> void;
		auto respond() noexcept(false) -> void;

		// 本机交互
		[[nodiscard]] auto locked() const noexcept -> bool;
		auto publish() noexcept -> void;
		[[nodiscard]] auto authenticate(std::string_view text) const noexcept -> bool;
		auto interact(std::string_view text) noexcept -> void;
		[[nodiscard]] auto reply(const nlohmann::json& indices, const flow::PlayerDecisionView& question) noexcept(false) -> bool;
		[[nodiscard]] auto intent(const nlohmann::json& message) noexcept(false) -> bool;

	public:
		Host(boost::asio::io_context& context, Config config) noexcept;

		auto start() noexcept(false) -> void;
	};
}
