#pragma once

#include <cg/flow/player_session.hpp>
#include <cg/client/session.hpp>

#include <doctest/doctest.h>

namespace cg::test
{
	// 正常推进用例同时检查入口接受与执行结果,避免只比较 IDLE 掩盖结算失败
	[[nodiscard]] inline auto checked_status(const flow::DuelSession::progress_result_type& result) -> flow::SessionStatus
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

	[[nodiscard]] inline auto active_update(const flow::Duel& duel, const content::CardSet& cards, const flow::DuelConfig& config) -> service::PlayerUpdate
	{
		flow::DuelSession session{1, cards, config};
		REQUIRE(session.restore(duel.snapshot()));
		flow::PlayerSession player{session, duel.turn().turn_player()};
		return {flow::SessionStatus::IDLE, player.view().value(), {}, player.action_context()};
	}

	// 用正式操作库从单席更新构造可提交动作,不依赖服务端的枚举顺序。
	template<typename Action>
	[[nodiscard]] auto choices(const service::PlayerUpdate& update) -> std::vector<Action>
	{
		client::Session client{update.actions.value().id.session, update.view.viewer};
		REQUIRE(client.apply(update));
		std::vector<Action> result;
		for (const auto& choice: client.choices())
		{
			if (const auto* action = std::get_if<Action>(&choice))
			{
				result.push_back(*action);
			}
		}
		return result;
	}
}
