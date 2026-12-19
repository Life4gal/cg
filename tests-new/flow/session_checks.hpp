#pragma once

#include <cg/flow/player_session.hpp>

#include <doctest/doctest.h>

namespace cg::test
{
	// 正常推进用例同时检查入口接受与执行结果,避免只比较 IDLE 掩盖结算失败
	[[nodiscard]] inline auto checked_status(const flow::DuelSession::progress_result_type& result) -> flow::DuelSession::Status
	{
		REQUIRE(result.has_value());
		REQUIRE_FALSE(result->execution_error.has_value());
		return result->status;
	}

	// 让关注后续代价、对象或结算的用例显式完成手牌魔法选列
	[[nodiscard]] inline auto place_hand_spell(flow::DuelSession& session) -> flow::DuelSession::progress_result_type
	{
		const auto request = session.pending().value();
		REQUIRE(std::holds_alternative<flow::DecisionRequest::SpellTrapLocationDecision>(request.payload));
		return session.reply(request.player, request.id, {0});
	}
}
