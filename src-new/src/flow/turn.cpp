#include <cg/flow/turn.hpp>

#include <algorithm>

namespace cg::flow
{
	Turn::Turn(const domain::Player first_player, const domain::TurnId turn_id, const domain::Phase phase) noexcept
		: turn_player_{first_player},
		  turn_id_{turn_id},
		  phase_{phase} {}

	Turn::Turn(const domain::Player first_player) noexcept
		: Turn{first_player, domain::TurnId{1}, domain::Phase::DRAW} {}

	auto Turn::turn_player() const noexcept -> domain::Player
	{
		return turn_player_;
	}

	auto Turn::turn_id() const noexcept -> domain::TurnId
	{
		return turn_id_;
	}

	auto Turn::is_first_turn() const noexcept -> bool
	{
		return std::to_underlying(turn_id_) == 1;
	}

	auto Turn::phase() const noexcept -> domain::Phase
	{
		return phase_;
	}

	auto Turn::available_phase_order() const noexcept -> std::span<const domain::Phase>
	{
		if (is_first_turn())
		{
			return first_order;
		}

		return full_order;
	}

	auto Turn::next_phase() const noexcept -> std::optional<domain::Phase>
	{
		const auto phases = available_phase_order();

		const auto it = std::ranges::find(phases, phase_);
		if (it == phases.end())
		{
			// 不存在的阶段?
			// 理论上不可能
			return std::nullopt;
		}

		const auto next = std::next(it);
		if (next == phases.end())
		{
			// 结束阶段
			return std::nullopt;
		}

		return *next;
	}

	auto Turn::advance_phase() noexcept -> bool
	{
		const auto next = next_phase();
		if (!next.has_value())
		{
			return false;
		}

		// 设置为下一阶段
		phase_ = *next;

		return true;
	}

	auto Turn::end_turn() noexcept -> bool
	{
		if (phase_ != domain::Phase::END)
		{
			return false;
		}

		turn_player_ = domain::opponent_of(turn_player_);
		turn_id_ = static_cast<domain::TurnId>(std::to_underlying(turn_id_) + 1);
		phase_ = domain::Phase::DRAW;

		return true;
	}
}
