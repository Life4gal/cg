#include <cg/execution/chain.hpp>

// #include <algorithm>
#include <ranges>

namespace cg::execution
{
	auto Chain::negate_activation(const std::size_t index) noexcept -> bool
	{
		if (index >= size())
		{
			return false;
		}

		auto& link = (*this)[index];

		link.flags_.add_with(ChainLink::Flag::ACTIVATION_NEGATED);

		return true;
	}

	auto Chain::negate_effect(const std::size_t index) noexcept -> bool
	{
		if (index >= size())
		{
			return false;
		}

		auto& link = (*this)[index];

		link.flags_.add_with(ChainLink::Flag::EFFECT_NEGATED);

		return true;
	}

	auto Chain::set_mutex_inserted(const std::size_t index, const bool inserted) noexcept -> bool
	{
		if (index >= size())
		{
			return false;
		}

		auto& link = (*this)[index];

		link.mutex_inserted_ = inserted;

		return true;
	}

	auto Chain::build() noexcept -> void
	{
		for (auto [index, link]: *this | std::views::enumerate)
		{
			link.context_.chain = {.chain = *this, .link_index = static_cast<std::size_t>(index)};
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
