#include <cg/execution/chain.hpp>

#include <algorithm>
#include <ranges>

#include <libassert/assert.hpp>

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

	auto Chain::allows_activation(const state::reference_slot_type source, const dsl::EffectRef effect, const dsl::UsageRestriction& usage) const noexcept -> bool
	{
		if (!usage.kind.contains(dsl::UsageKind::CHAIN_PER_CARD))
		{
			return true;
		}

		const auto matches = [&](const ChainLink& link) noexcept -> bool
		{
			return link.effect_ref() == effect && link.source() == source && link.source_relation().related();
		};
		return std::ranges::count_if(*this, matches) < usage.count;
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
		LIBASSERT_DEBUG_ASSERT(size() < EventWindow::max_chain_link);

		EventWindowList windows{};
		// 连锁逆序处理,所以按建链顺序遇到的第一个发动有效的环最后处理
		// 0表示没有这样的环
		EventWindow::size_type last = 0;

		// 发动时的事件按建链顺序发生,即使发动被无效也保留已支付的代价
		for (const auto [index, link]: *this | std::views::enumerate)
		{
			const auto number = static_cast<EventWindow::size_type>(index + 1);
			if (last == 0 && !link.activation_negated())
			{
				last = number;
			}

			for (const auto& event: link.context().pending_events)
			{
				if (event.stage != PendingEvent::Stage::ACTIVATION)
				{
					break;
				}

				windows.emplace_back(event, number);
			}
		}

		// 发动无效的环跳过处理
		// 仅效果无效或没有产生事件的环依然经过处理
		for (const auto [index, link]: *this | std::views::enumerate | std::views::reverse)
		{
			if (link.activation_negated())
			{
				continue;
			}

			const auto number = static_cast<EventWindow::size_type>(index + 1);
			for (const auto& event: link.context().pending_events)
			{
				if (event.stage == PendingEvent::Stage::ACTIVATION)
				{
					continue;
				}

				// 例如连锁2抽卡后,连锁1发动无效则保留抽卡时点,仅效果无效则错过时点
				auto& window = windows.emplace_back(event, number);
				window.current = window.current && number == last;
			}
		}

		return windows;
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
