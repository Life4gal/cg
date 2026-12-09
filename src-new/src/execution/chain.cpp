#include <cg/execution/chain.hpp>

// #include <algorithm>
#include <ranges>

namespace cg::execution
{
	auto Chain::collect_event_windows() const noexcept -> EventWindowList
	{
		return
				// 遍历整个链环
				*this |
				// 拿到链的上下文的pending_events
				std::views::transform(
					[](const ChainLink& link) noexcept -> const PendingEventList&
					{
						return link.context().pending_events;
					}
				) |
				// 平摊: vector<PendingEventList> -> vector<PendingEvent>
				std::views::join |
				std::ranges::to<EventWindowList>();
	}

	auto Chain::collect_actions() const noexcept -> PendingActionList
	{
		return
				// 遍历整个链环
				*this |
				// 拿到链的上下文的pending_actions
				std::views::transform(
					[](const ChainLink& link) noexcept -> const PendingActionList&
					{
						return link.context().pending_actions;
					}
				) |
				// 平摊: vector<PendingActionList> -> vector<PendingAction>
				std::views::join |
				std::ranges::to<PendingActionList>();
	}
}
