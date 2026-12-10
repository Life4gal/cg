#pragma once

#include <cg/domain/player.hpp>
#include <cg/domain/win.hpp>

namespace cg::flow
{
	// 胜负结果
	class Outcome
	{
	public:
		domain::Player winner;
		domain::WinReason reason;
	};
}
