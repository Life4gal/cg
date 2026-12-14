#include <cg/execution/chain.hpp>

#include <ranges>

namespace cg::execution
{
	auto Context::has_chain() const noexcept -> bool
	{
		return chain.has_value();
	}

	auto Context::has_linked_chain() const noexcept -> bool
	{
		return has_chain() && chain->link_index != 0 && chain->link_index <= chain->chain.get().size();
	}

	auto Context::previous_link(const std::size_t offset) const noexcept -> ChainLink*
	{
		if (!has_linked_chain() || offset >= chain->link_index)
		{
			return nullptr;
		}

		const auto index = chain->link_index - 1 - offset;

		return &chain->chain.get()[index];
	}

	auto Chain::build() noexcept -> void
	{
		for (auto [index, link]: *this | std::views::enumerate)
		{
			link.context().chain = {.chain = *this, .link_index = static_cast<std::size_t>(index)};
		}
	}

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
