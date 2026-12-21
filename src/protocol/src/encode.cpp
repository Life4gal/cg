#include <cg/protocol/fields.hpp>

namespace cg::protocol
{
	[[nodiscard]] auto name(const flow::SessionStatus status) noexcept -> std::string_view
	{
		switch (status)
		{
			case flow::SessionStatus::IDLE:
			{
				return "idle";
			}
			case flow::SessionStatus::WAITING:
			{
				return "waiting";
			}
			case flow::SessionStatus::FINISHED:
			{
				return "finished";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	[[nodiscard]] auto name(const service::DeliveryError error) noexcept -> std::string_view
	{
		switch (error)
		{
			case service::DeliveryError::INVALID_ACK:
			{
				return "invalid_ack";
			}
			case service::DeliveryError::CATCHING_UP:
			{
				return "catching_up";
			}
			case service::DeliveryError::QUEUE_FULL:
			{
				return "queue_full";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	[[nodiscard]] auto name(const service::Disconnected&) noexcept -> std::string_view
	{
		return "disconnected";
	}

	namespace
	{
		[[nodiscard]] auto player_message(const std::string_view type, const session_type session, const sequence_type sequence, const service::PlayerUpdate& value) noexcept -> std::string
		{
			nlohmann::json message
			{
					{"version", version},
					{"type", type},
					{"session", std::to_string(session)},
					{"seq", std::to_string(sequence)},
					{"status", name(value.status)},
					{"view", value.view},
					{"pending", nullptr},
					{"actions", value.actions ? nlohmann::json(*value.actions) : nlohmann::json(nullptr)},
			};

			if (!value.pending)
			{
				message["pending_error"] = protocol::name(value.pending.error());
			}
			else if (*value.pending)
			{
				message["pending"] = **value.pending;
			}

			return message.dump();
		}
	}

	[[nodiscard]] auto name(const domain::RejectReason reason) noexcept -> std::string_view
	{
		switch (reason)
		{
			case domain::RejectReason::NOT_YOUR_TURN:
			{
				return "not_your_turn";
			}
			case domain::RejectReason::WRONG_PHASE:
			{
				return "wrong_phase";
			}
			case domain::RejectReason::ZONE_OCCUPIED:
			{
				return "zone_occupied";
			}
			case domain::RejectReason::ZONE_LOCKED:
			{
				return "zone_locked";
			}
			case domain::RejectReason::WRONG_POSITION:
			{
				return "wrong_position";
			}
			case domain::RejectReason::INVALID_TARGET:
			{
				return "invalid_target";
			}
			case domain::RejectReason::CANNOT_ACTIVATE:
			{
				return "cannot_activate";
			}
			case domain::RejectReason::ALREADY_PERFORMED:
			{
				return "already_performed";
			}
			case domain::RejectReason::NOT_INITIALIZED:
			{
				return "not_initialized";
			}
			case domain::RejectReason::DUEL_FINISHED:
			{
				return "duel_finished";
			}
			case domain::RejectReason::CANCELLED:
			{
				return "cancelled";
			}
			case domain::RejectReason::TIMEOUT:
			{
				return "timeout";
			}
			case domain::RejectReason::RESOLUTION_FAILED:
			{
				return "resolution_failed";
			}
			case domain::RejectReason::UNSUPPORTED_DECISION_VIEW:
			{
				return "unsupported_decision_view";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto bound(const session_type session, const domain::Player player, const service::PlayerSynchronization& state) noexcept -> std::string
	{
		return nlohmann::json
		{
				{"version", version},
				{"type", "bound"},
				{"session", std::to_string(session)},
				{"player", name(player)},
				{"acknowledged", std::to_string(state.acknowledged)},
				{"seq", std::to_string(state.sequence)},
		}.dump();
	}

	auto update(const session_type session, const service::PlayerMessage& message) noexcept -> std::string
	{
		return player_message("update", session, message.sequence, message.update);
	}

	auto synchronize(const session_type session, const service::PlayerSynchronization& state) noexcept -> std::string
	{
		return player_message("sync", session, state.sequence, state.current.value());
	}

	auto options(const request_id_type request, const std::optional<flow::PlayerActionView>& view) noexcept -> std::string
	{
		return nlohmann::json
		{
				{"version", version},
				{"type", "options"},
				{"request_id", std::to_string(request)},
				{"options", view ? nlohmann::json(*view) : nlohmann::json(nullptr)}
		}.dump();
	}

	auto result(const request_id_type request, const std::expected<void, service::PlayerError>& outcome) noexcept -> std::string
	{
		nlohmann::json message
		{
				{"version", version},
				{"type", "result"},
				{"request_id", std::to_string(request)},
				{"accepted", outcome.has_value()}
		};

		if (!outcome)
		{
			message["reason"] = std::visit(
				[](const auto& reason)
				{
					return name(reason);
				},
				outcome.error()
			);
		}

		return message.dump();
	}

	auto error(const std::string_view reason) noexcept -> std::string
	{
		return nlohmann::json
		{
				{"version", version},
				{"type", "error"},
				{"reason", reason}
		}.dump();
	}

	auto closed() noexcept -> std::string
	{
		return nlohmann::json
		{
				{"version", version},
				{"type", "closed"}
		}.dump();
	}
}
