#pragma once

#include <cg/flow/action_context.hpp>
#include <cg/flow/duel_session.hpp>
#include <cg/flow/player_options.hpp>
#include <cg/flow/player_view_builder.hpp>

namespace cg::flow
{
	// 每席一个,借用同一权威会话,按局串行访问
	class PlayerSession
	{
	public:
		using progress_result_type = DuelSession::progress_result_type;
		using indices_type = DuelSession::indices_type;
		using index_type = indices_type::value_type;

	private:
		std::reference_wrapper<DuelSession> session_;
		PlayerViewBuilder builder_;

		[[nodiscard]] auto available_actions(const CatalogId& id) const noexcept -> result_type<CatalogEntries>;
		[[nodiscard]] auto start_summon(const CatalogId& id, const PlayerActionView::Summon& summon) noexcept -> progress_result_type;

	public:
		PlayerSession(DuelSession& session, domain::Player player) noexcept;

		// 每次推进后更新身份记忆,同一批展示分别交给双方过滤
		[[nodiscard]] auto view(std::span<const execution::Disclosure> disclosures = {}) noexcept -> result_type<PlayerView>;
		// 恢复快照后清除身份记忆,同局重连沿用原视角
		auto reset() noexcept -> void;

		// 本席主动操作所需的事实,仅在本席有主动权时提供
		[[nodiscard]] auto action_context() const noexcept -> std::optional<ActionContext>;
		// 只展开本席此刻可用的动作,下标仅在该局本轮目录内有效
		[[nodiscard]] auto expand(CatalogAction action) const noexcept -> result_type<std::optional<PlayerActionView>>;
		[[nodiscard]] auto start(const CatalogId& id, const PlayerActionInput& input) noexcept -> progress_result_type;

		// 空闲或他人应答时返回空,无法完整表示时返回UNSUPPORTED_DECISION_VIEW
		[[nodiscard]] auto pending() const noexcept -> result_type<std::optional<PlayerDecisionView>>;
		[[nodiscard]] auto reply(DecisionId id, indices_type indices) noexcept -> progress_result_type;
	};
}
