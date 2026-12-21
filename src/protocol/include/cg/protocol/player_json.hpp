#pragma once

#include <string_view>

#include <cg/service/player_message.hpp>

#include <nlohmann/json_fwd.hpp>

// 对局协议和本机渲染协议共用的单席字段
namespace cg::protocol
{
	[[nodiscard]] auto name(flow::CatalogAction action) noexcept -> std::string_view;
	[[nodiscard]] auto name(flow::SessionStatus status) noexcept -> std::string_view;
	[[nodiscard]] auto name(service::DeliveryError error) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::RejectReason reason) noexcept -> std::string_view;
	[[nodiscard]] auto name(const service::Disconnected& error) noexcept -> std::string_view;
}

namespace cg::flow
{
	auto to_json(nlohmann::json& result, const PlayerView& view) noexcept -> void;
	auto to_json(nlohmann::json& result, const CardLocation& location) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerActionView::Candidate& candidate) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView& view) noexcept -> void;
}
