#pragma once

#include <deque>

#include <cg/service/delivery_limits.hpp>
#include <cg/service/player_message.hpp>

namespace cg::service
{
	// 由房间在本局临界区内操作,每次只提供队首一条消息
	class DeliveryQueue
	{
	public:
		using message_type = PlayerMessage::pointer_type;
		using sequence_type = PlayerMessage::sequence_type;
		using size_type = DeliveryLimits::size_type;

	private:
		std::deque<message_type> messages_;
		size_type bytes_;
		sequence_type acknowledged_;
		bool offered_;

	public:
		DeliveryQueue() noexcept;

		[[nodiscard]] auto acknowledged() const noexcept -> sequence_type;
		[[nodiscard]] auto sequence() const noexcept -> sequence_type;
		[[nodiscard]] auto full(const DeliveryLimits& limits) const noexcept -> bool;

		auto push(PlayerUpdate update) -> void;
		// 每次换线都需重新向新连接提供队首,旧连接的在途消息仍归本席所有
		auto rebind() noexcept -> void;
		[[nodiscard]] auto next() noexcept -> message_type;
		[[nodiscard]] auto acknowledge(sequence_type sequence) noexcept -> bool;
	};
}
