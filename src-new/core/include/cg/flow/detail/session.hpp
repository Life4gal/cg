#pragma once

#include <cg/flow/rejection.hpp>

namespace cg::flow::detail
{
	[[nodiscard]] constexpr auto busy() noexcept -> std::unexpected<Rejection>
	{
		return fail(domain::RejectReason::ALREADY_PERFORMED, "an action is waiting for a decision");
	}

	[[nodiscard]] constexpr auto invalid_reply() -> std::unexpected<Rejection>
	{
		return fail(domain::RejectReason::INVALID_TARGET, "invalid decision reply");
	}
}
