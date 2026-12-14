#pragma once

#include <optional>

#include <cg/domain/player.hpp>
#include <cg/domain/win.hpp>

namespace cg::flow
{
	// 胜负结果
	class Outcome
	{
	public:
		std::optional<domain::Player> winner;
		domain::WinReason reason;

		[[nodiscard]] auto is_draw() const noexcept -> bool
		{
			return !winner.has_value();
		}
	};
}
