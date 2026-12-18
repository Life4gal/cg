#pragma once

#include <optional>

#include <cg/service/match_driver.hpp>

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

	class DeliveryLimits
	{
	public:
		using size_type = std::size_t;

		// 每席未确认更新数量
		constexpr static size_type max_pending_message_count = 64;
		// 每席保留数据估算水位
		constexpr static size_type max_pending_data_size = 4uz * 1024 * 1024;

		size_type messages{max_pending_message_count};
		// 按自有容器容量估算,达到水位后暂停下一次推进
		size_type bytes{max_pending_data_size};
	};

	enum class DeliveryError : std::uint8_t
	{
		INVALID_ACK,
		CATCHING_UP,
		QUEUE_FULL,
	};
}
