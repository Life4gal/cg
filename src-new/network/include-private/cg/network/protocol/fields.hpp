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
	[[nodiscard]] auto name(domain::RejectReason reason) noexcept -> std::string_view;

	[[nodiscard]] auto encode(const flow::PlayerView& view) noexcept -> nlohmann::json;
	[[nodiscard]] auto encode(const flow::PlayerActionView& view) noexcept -> nlohmann::json;
	[[nodiscard]] auto encode(const flow::PlayerDecisionView& view) noexcept -> nlohmann::json;
}
