#pragma once

#include <cg/execution/decision.hpp>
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

	[[nodiscard]] constexpr auto respondent(const execution::Decision& decision) noexcept -> domain::Player
	{
		return std::visit(
			[](const auto& question) noexcept -> domain::Player
			{
				return question.player;
			},
			decision
		);
	}
}
