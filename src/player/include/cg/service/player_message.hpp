#pragma once

#include <memory>
#include <optional>
#include <variant>

#include <cg/service/player_update.hpp>

namespace cg::service
{
	// 每席独立编号,同一更新中的展示按原顺序一并确认
	class PlayerMessage
	{
	public:
		using sequence_type = std::uint64_t;

		using pointer_type = std::shared_ptr<const PlayerMessage>;

		sequence_type sequence;
		PlayerUpdate update;
	};

	// 在同一临界区读取确认位置和当前局面,初始化前current为空
	class PlayerSynchronization
	{
	public:
		using sequence_type = PlayerMessage::sequence_type;

		sequence_type acknowledged;
		sequence_type sequence;
		std::optional<PlayerUpdate> current;
	};

	class Disconnected {};

	enum class DeliveryError : std::uint8_t
	{
		INVALID_ACK,
		CATCHING_UP,
		QUEUE_FULL,
	};

	class PlayerError : public std::variant<Disconnected, DeliveryError, domain::RejectReason>
	{
	public:
		using variant::variant;
	};
}
