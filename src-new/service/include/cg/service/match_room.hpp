#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include <cg/flow/match_driver.hpp>
#include <cg/flow/match_record.hpp>

namespace cg::service
{
	// 每局独立串行推进
	// 服务端完成身份核验后为固定席位签发连接
	class MatchRoom
	{
		class State;

	public:
		// 只有持有当前连接的接收者能取走该席位的单人更新
		class Connection
		{
			friend class MatchRoom;

		public:
			class Disconnected {};

			using error_type = std::variant<Disconnected, domain::RejectReason>;

			template<typename T = void>
			using result_type = std::expected<T, error_type>;

		private:
			std::weak_ptr<State> state_;

			domain::Player player_;
			std::uint64_t generation_;

			Connection(const std::shared_ptr<State>& state, domain::Player player, std::uint64_t generation) noexcept;

			template<typename T, typename Operation>
			[[nodiscard]] auto access(Operation operation) const noexcept -> result_type<T>;

		public:
			// 空表示当前没有待取消息,换线或关闭后返回Disconnected
			[[nodiscard]] auto receive() const noexcept -> result_type<std::optional<flow::PlayerUpdate>>;
			[[nodiscard]] auto expand(flow::CatalogAction action) const noexcept -> result_type<std::optional<flow::PlayerActionView>>;
			[[nodiscard]] auto start(const flow::CatalogId& id, std::size_t index) const noexcept -> result_type<>;
			[[nodiscard]] auto reply(const flow::DecisionId& id, std::vector<std::size_t> indices) const noexcept -> result_type<>;
			[[nodiscard]] auto disconnect() const noexcept -> result_type<>;
		};

	private:
		std::shared_ptr<State> state_;

		[[nodiscard]] auto get_state() noexcept -> State&;

	public:
		// 局号由服务端分配,开局前绑定双方,同一席位再次绑定会替换旧连接
		MatchRoom(std::uint64_t session, const content::CardSet& cards, const flow::DuelConfig& config, bool record = false) noexcept;

		MatchRoom(const MatchRoom&) noexcept = delete;
		auto operator=(const MatchRoom&) noexcept -> MatchRoom& = delete;
		MatchRoom(MatchRoom&&) noexcept = delete;
		auto operator=(MatchRoom&&) noexcept -> MatchRoom& = delete;

		~MatchRoom() noexcept = default;

		[[nodiscard]] auto connect(domain::Player player) noexcept -> flow::result_type<Connection>;
		[[nodiscard]] auto initialize() noexcept -> flow::result_type<>;
		// 执行中途失败也会投递已发生的局面变化,详细诊断由服务端取走
		[[nodiscard]] auto take_errors() noexcept -> std::vector<flow::Rejection>;
		// 终局后仍可重连查看结果,关闭时释放驱动和待发消息,移交可选记录
		[[nodiscard]] auto close() noexcept -> std::optional<flow::MatchRecord>;
	};
}
