#pragma once

#include <cstdint>

namespace cg::flow
{
	enum class SessionStatus : std::uint8_t
	{
		IDLE,
		WAITING,
		FINISHED,
	};
}
