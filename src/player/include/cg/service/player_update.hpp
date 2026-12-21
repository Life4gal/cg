#pragma once

#include <expected>
#include <optional>

#include <cg/domain/reject_reason.hpp>

#include <cg/flow/action_context.hpp>
#include <cg/flow/player_options.hpp>
#include <cg/flow/player_view.hpp>
#include <cg/flow/session_status.hpp>

namespace cg::service
{
	// 单个接收者的自有数据
	// 待答视图无法表达时保留挂起状态与错误原因
	class PlayerUpdate
	{
	public:
		using pending_type = std::expected<std::optional<flow::PlayerDecisionView>, domain::RejectReason>;

		flow::SessionStatus status;
		flow::PlayerView view;
		pending_type pending;
		std::optional<flow::ActionContext> actions;
	};
}
