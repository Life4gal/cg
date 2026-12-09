#include <cg/flow/timing.hpp>

#include <algorithm>
#include <ranges>

#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] constexpr auto fail(const domain::RejectReason reason, std::string detail) -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = reason, .detail = std::move(detail)}};
		}

		// 决策是否合法:索引在范围内、不重复;必发组必须全选
		[[nodiscard]] auto valid_selection(const std::vector<std::size_t>& indices, const std::size_t size, const bool optional) noexcept -> bool
		{
			std::vector sorted{indices};
			std::ranges::sort(sorted);

			if (const auto [unique_end, last] = std::ranges::unique(sorted);
				unique_end != last)
			{
				// 重复索引
				return false;
			}

			if (std::ranges::any_of(
				indices,
				[size](const std::size_t index) noexcept
				{
					return index >= size;
				}
			))
			{
				return false;
			}

			return optional || indices.size() == size;
		}
	}

	Timing::Timing(execution::Interpreter& interpreter, execution::Selector& selector) noexcept
		: interpreter_{interpreter},
		  selector_{selector} {}

	auto Timing::decide(
		const execution::TriggeredEffectList& triggered,
		const domain::Player turn_player
	) const noexcept -> std::optional<execution::TriggeredEffectList>
	{
		// SEGOC:必发优先;同组内回合玩家优先
		const auto opponent = domain::opponent_of(turn_player);

		execution::TriggeredEffectList chosen{};

		for (const auto optional: {false, true})
		{
			for (const auto player: {turn_player, opponent})
			{
				const auto group =
						triggered |
						std::views::filter(
							[optional, player](const execution::TriggeredEffect& entry) noexcept -> bool
							{
								return entry.trigger.get().optional == optional && entry.controller == player;
							}
						) |
						std::ranges::to<execution::TriggeredEffectList>();

				const auto selected = choose(group, player, optional);
				if (!selected.has_value())
				{
					return std::nullopt;
				}

				chosen.insert(chosen.end(), selected->begin(), selected->end());
			}
		}

		return chosen;
	}

	auto Timing::choose(
		const execution::TriggeredEffectList& group,
		const domain::Player player,
		const bool optional
	) const noexcept -> std::optional<execution::TriggeredEffectList>
	{
		if (group.empty())
		{
			return execution::TriggeredEffectList{};
		}

		std::vector<execution::TriggerChoice> candidates{};
		candidates.reserve(group.size());

		for (const auto& entry: group)
		{
			candidates.emplace_back(
				execution::TriggerChoice
				{
						.controller = entry.controller,
						.source = execution::EffectSource{.card = entry.instance, .index = entry.effect.get().index},
						.window = entry.window,
						.optional = optional,
				}
			);
		}

		const execution::TriggerDecision decision{.player = player, .optional = optional, .candidates = candidates};

		const auto indices = selector_.choose_triggers(decision);
		if (!valid_selection(indices, group.size(), optional))
		{
			return std::nullopt;
		}

		execution::TriggeredEffectList chosen{};
		chosen.reserve(indices.size());

		for (const auto index: indices)
		{
			chosen.push_back(group[index]);
		}

		return chosen;
	}

	auto Timing::open(const std::span<const execution::EventWindow> windows, const domain::Player turn_player) const noexcept -> result_type<>
	{
		if (windows.empty())
		{
			return {};
		}

		std::vector<execution::EventWindow> pending{windows.begin(), windows.end()};

		for (std::size_t round = 0; round < max_rounds; ++round)
		{
			const auto triggered = interpreter_.collect_triggered(pending, turn_player);
			if (triggered.empty())
			{
				return {};
			}

			auto chosen = decide(triggered, turn_player);
			if (!chosen.has_value())
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "trigger decision rejected");
			}

			auto chain = interpreter_.build_chain(*chosen);
			if (chain.empty())
			{
				// 驱动选择不发动
				return {};
			}

			std::ignore = interpreter_.resolve(chain);

			// 结算产生的事件开启下一轮
			// - 事件按链环聚合:激活与结算都写在各自link的上下文里
			// - 同一时点的多个事件是并发的,先后顺序不影响触发收集
			pending =
					// 遍历整个链环
					chain |
					// 拿到链的上下文的pending_events
					std::views::transform(
						[](const execution::ChainLink& link) noexcept -> const execution::PendingEventList&
						{
							return link.context().pending_events;
						}
					) |
					// 平摊: vector<execution::PendingEventList> -> vector<execution::PendingEvent>
					std::views::join |
					// // execution::PendingEvent -> execution::EventWindow
					// std::views::transform(
					// 	[](const execution::PendingEvent& event) noexcept -> execution::EventWindow
					// 	{
					// 		return execution::EventWindow{event.code, event.card};
					// 	}
					// ) |
					std::ranges::to<std::vector<execution::EventWindow>>();

			if (pending.empty())
			{
				return {};
			}
		}

		return fail(domain::RejectReason::CANNOT_ACTIVATE, "timing rounds exceeded");
	}
}
