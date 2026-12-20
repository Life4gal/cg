#pragma once

#include <array>
#include <string_view>

#include <cg/network/protocol/message.hpp>

#include <nlohmann/json.hpp>

namespace cg::network::protocol
{
	class ActionName
	{
	public:
		flow::CatalogAction action;
		std::string_view name;
	};

	constexpr std::array actions
	{
			ActionName{.action = flow::CatalogAction::ADVANCE_PHASE, .name = "advance_phase"},
			ActionName{.action = flow::CatalogAction::NORMAL_SUMMON, .name = "normal_summon"},
			ActionName{.action = flow::CatalogAction::SET_SUMMON, .name = "set_summon"},
			ActionName{.action = flow::CatalogAction::FLIP_SUMMON, .name = "flip_summon"},
			ActionName{.action = flow::CatalogAction::CHANGE_POSITION, .name = "change_position"},
			ActionName{.action = flow::CatalogAction::DECLARE_ATTACK, .name = "declare_attack"},
			ActionName{.action = flow::CatalogAction::ACTIVATE, .name = "activate"},
			ActionName{.action = flow::CatalogAction::SET_SPELL_TRAP, .name = "set_spell_trap"},
	};

	[[nodiscard]] auto name(domain::Player player) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Zone zone) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Position position) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Phase phase) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::RejectReason reason) noexcept -> std::string_view;
}

// 玩家协议的字段映射仅供网络模块使用
namespace cg::flow
{
	auto to_json(nlohmann::json& result, const PlayerView::Card& card) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerView::Zone& zone) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerView::FieldSlot& slot) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerView& view) noexcept -> void;

	auto to_json(nlohmann::json& result, const CatalogId& id) noexcept -> void;
	auto to_json(nlohmann::json& result, const DecisionId& id) noexcept -> void;
	auto to_json(nlohmann::json& result, const CardLocation& location) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::SelectionCard& selection) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerActionView::Candidate& candidate) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::TriggerOrderDecision::Choice& choice) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::ChainResponseDecision::Choice& choice) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::AttackReplayDecision::Choice& choice) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerActionView& view) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView& view) noexcept -> void;

	auto from_json(const nlohmann::json& value, CatalogId& id) noexcept(false) -> void;
	auto from_json(const nlohmann::json& value, DecisionId& id) noexcept(false) -> void;
}
