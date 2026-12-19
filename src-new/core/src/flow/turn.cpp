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

	auto Turn::next_phases() const noexcept -> std::span<const domain::Phase>
	{
		// 主要阶段1可以直接结束,进入战斗阶段后才有主要阶段2
		if (phase_ == domain::Phase::MAIN_1 && !is_first_turn())
		{
			constexpr static std::array choices{domain::Phase::BATTLE, domain::Phase::END};
			return choices;
		}

		const auto phases = available_phase_order();
		const auto it = std::ranges::find(phases, phase_);
		if (it == phases.end() || std::next(it) == phases.end())
		{
			return {};
		}

		return {std::next(it), 1};
	}

	auto Turn::next_phase() const noexcept -> std::optional<domain::Phase>
	{
		const auto choices = next_phases();
		if (choices.empty())
		{
			return std::nullopt;
		}

		return choices.front();
	}

	auto Turn::advance_phase() noexcept -> bool
	{
		const auto next = next_phase();
		return next && advance_phase(*next);
	}

	auto Turn::advance_phase(const domain::Phase destination) noexcept -> bool
	{
		if (!std::ranges::contains(next_phases(), destination))
		{
			return false;
		}

		phase_ = destination;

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
