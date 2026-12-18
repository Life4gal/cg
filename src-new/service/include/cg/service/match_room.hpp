#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include <cg/flow/match_record.hpp>
#include <cg/service/player_message.hpp>

namespace cg::service
{
	// 每局独立串行推进
	// 服务端完成身份核验后为固定席位签发连接
	class MatchRoom
	{
		class State;

		using generation_type = std::uint64_t;

	public:
		using session_type = MatchDriver::session_type;
		using errors_type = std::vector<flow::Rejection>;

		// 只有持有当前连接的接收者能读取该席位的单人更新
		class Connection
		{
			friend class MatchRoom;

		public:
			class Disconnected {};

			using message_type = PlayerMessage::pointer_type;
			using sequence_type = PlayerMessage::sequence_type;
			using indices_type = MatchDriver::indices_type;
			using index_type = MatchDriver::index_type;

			using error_type = std::variant<Disconnected, DeliveryError, domain::RejectReason>;

			template<typename T = void>
			using result_type = std::expected<T, error_type>;

		private:
			std::weak_ptr<State> state_;

			domain::Player player_;
			generation_type generation_;

			Connection(const std::shared_ptr<State>& state, domain::Player player, generation_type generation) noexcept;

			template<typename T, typename Operation>
			[[nodiscard]] auto access(Operation operation) const noexcept -> result_type<T>;

		public:
			// 空指针表示已追上当前进度,确认前重复读取返回同一条消息
			[[nodiscard]] auto next() const noexcept -> result_type<message_type>;
			[[nodiscard]] auto acknowledge(sequence_type sequence) const noexcept -> result_type<>;
			// 当前局面沿用本席身份记忆,历史展示仅通过next补发
			[[nodiscard]] auto synchronize() const noexcept -> result_type<PlayerSynchronization>;

			[[nodiscard]] auto expand(flow::CatalogAction action) const noexcept -> result_type<std::optional<flow::PlayerActionView>>;
			[[nodiscard]] auto start(const flow::CatalogId& id, index_type index) const noexcept -> result_type<>;
			[[nodiscard]] auto reply(const flow::DecisionId& id, indices_type indices) const noexcept -> result_type<>;
			[[nodiscard]] auto disconnect() const noexcept -> result_type<>;
		};

	private:
		std::shared_ptr<State> state_;

		[[nodiscard]] auto get_state() noexcept -> State&;

	public:
		// 局号由服务端分配,开局前绑定双方,同一席位再次绑定会替换旧连接
		MatchRoom(session_type session, const content::CardSet& cards, const flow::DuelConfig& config, bool record = false, DeliveryLimits limits = {}) noexcept;

		MatchRoom(const MatchRoom&) noexcept = delete;
		auto operator=(const MatchRoom&) noexcept -> MatchRoom& = delete;
		MatchRoom(MatchRoom&&) noexcept = delete;
		auto operator=(MatchRoom&&) noexcept -> MatchRoom& = delete;

		~MatchRoom() noexcept = default;

		[[nodiscard]] auto connect(domain::Player player) noexcept -> flow::result_type<Connection>;
		[[nodiscard]] auto initialize() noexcept -> flow::result_type<>;
		// 执行中途失败也会投递已发生的局面变化,详细诊断由服务端取走
		[[nodiscard]] auto take_errors() noexcept -> errors_type;
		// 终局后仍可重连查看结果,关闭时释放驱动和待发消息,移交可选记录
		[[nodiscard]] auto close() noexcept -> std::optional<flow::MatchRecord>;
	};
}
