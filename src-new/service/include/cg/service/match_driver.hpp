#pragma once

#include <expected>
#include <optional>
#include <span>

#include <cg/flow/duel_session.hpp>

namespace cg::service
{
	// 单个接收者的自有数据
	// 待答视图无法表达时保留挂起状态与错误原因
	class PlayerUpdate
	{
	public:
		flow::DuelSession::Status status;
		flow::PlayerView view;
		std::expected<std::optional<flow::PlayerDecisionView>, domain::RejectReason> pending;
	};

	// 仅供权威端分发
	// 规则执行中途失败时,双方仍需同步已经发生的变化
	class MatchUpdate
	{
	public:
		PlayerUpdate first;
		PlayerUpdate second;
		std::optional<flow::Rejection> execution_error;
	};

	// 每局由调用方串行驱动
	// 每次推进交付双方输出,入口拒绝通过unexpected返回
	class MatchDriver
	{
	public:
		using session_type = flow::CatalogId::session_type;
		using indices_type = execution::DecisionWait::indices_type;
		using index_type = indices_type::value_type;

	private:
		flow::DuelSession session_;
		flow::PlayerViewBuilder first_;
		flow::PlayerViewBuilder second_;

		[[nodiscard]] auto player_update(
			flow::PlayerViewBuilder& builder,
			flow::DuelSession::Status status,
			std::span<const execution::Disclosure> disclosures
		) const noexcept -> PlayerUpdate;
		[[nodiscard]] auto update(flow::DuelSession::progress_result_type result) noexcept -> flow::result_type<MatchUpdate>;

	public:
		MatchDriver(session_type session, content::CardSet cards, flow::DuelConfig config) noexcept;
		// 建立一份新记录,调用方按局独占并保证记录的生命周期覆盖驱动
		MatchDriver(session_type session, const content::CardSet& cards, const flow::DuelConfig& config, flow::MatchRecord& record) noexcept;

		[[nodiscard]] auto initialize() noexcept -> flow::result_type<MatchUpdate>;
		[[nodiscard]] auto expand(domain::Player player, flow::CatalogAction action) const noexcept -> flow::result_type<std::optional<flow::PlayerActionView>>;
		[[nodiscard]] auto start(domain::Player player, const flow::CatalogId& id, index_type index) noexcept -> flow::result_type<MatchUpdate>;
		[[nodiscard]] auto reply(domain::Player player, const flow::DecisionId& id, indices_type indices) noexcept -> flow::result_type<MatchUpdate>;
		// 同局重连沿用该玩家的身份记忆,临时展示仅随推进交付
		[[nodiscard]] auto reconnect(domain::Player player) noexcept -> flow::result_type<PlayerUpdate>;

		// 权威端检查与恢复入口
		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto snapshot() const noexcept -> std::optional<flow::Snapshot>;
		[[nodiscard]] auto restore(const flow::Snapshot& snapshot) noexcept -> flow::result_type<MatchUpdate>;
	};
}
