#include <cg/service/delivery_queue.hpp>

#include <algorithm>
#include <limits>

namespace cg::service
{
	namespace
	{
		using size_type = DeliveryLimits::size_type;

		template<typename T>
		[[nodiscard]] auto storage(const std::vector<T>& values) noexcept -> size_type
		{
			return values.capacity() * sizeof(T);
		}

		[[nodiscard]] auto storage(const PlayerMessage& message) noexcept -> size_type
		{
			const auto& [status, view, pending, actions] = message.update;
			auto bytes = sizeof(message) + storage(view.field) + storage(view.zones) + storage(view.disclosures);

			bytes += std::ranges::fold_left(
				view.zones,
				size_type{0},
				[](const size_type total, const flow::PlayerView::Zone& zone) noexcept -> size_type
				{
					return total + storage(zone.cards);
				}
			);
			bytes += std::ranges::fold_left(
				view.field,
				size_type{0},
				[](const size_type total, const flow::PlayerView::FieldSlot& slot) noexcept -> size_type
				{
					return total + storage(slot.overlays);
				}
			);
			bytes += std::ranges::fold_left(
				view.disclosures,
				size_type{0},
				[](const size_type total, const execution::Disclosure& disclosure) noexcept -> size_type
				{
					return total + storage(disclosure.cards);
				}
			);

			if (pending && *pending)
			{
				bytes += std::visit(
					[]<typename Decision>(const Decision& decision)
					{
						if constexpr (std::is_same_v<Decision, flow::PlayerDecisionView::OverlaySelectionDecision>)
						{
							// 素材列表已计入场地格位
							return size_type{0};
						}
						else if constexpr (std::is_same_v<Decision, flow::PlayerDecisionView::XyzProcedureDecision>)
						{
							auto size = storage(decision.candidates);
							for (const auto& requirement: decision.candidates)
							{
								size += storage(requirement.candidates);
							}

							return size;
						}
						else if constexpr (requires { decision.selection.requirement; })
						{
							return storage(decision.selection.requirement.candidates);
						}
						else
						{
							return storage(decision.candidates);
						}
					},
					(*pending)->payload
				);
			}

			if (actions)
			{
				bytes += storage(actions->monsters) + storage(actions->activations) + storage(actions->set_zones);

				bytes += storage(actions->normal_summons);
				bytes += std::ranges::fold_left(
					actions->normal_summons,
					size_type{0},
					[](const size_type total, const execution::NormalSummonRequirementList& requirements) noexcept -> size_type
					{
						return total + storage(requirements);
					}
				);
				bytes += storage(actions->special_summons);
				bytes += std::ranges::fold_left(
					actions->special_summons,
					size_type{0},
					[](size_type total, const flow::SpecialSummonRouteView& requirement) noexcept -> size_type
					{
						if (const auto* selection = std::get_if<flow::SpecialSummonRouteView::HandSelection>(&requirement.requirement))
						{
							total += storage(selection->candidates);
						}
						else if (const auto* synchro = std::get_if<execution::SynchroRequirement>(&requirement.requirement))
						{
							total += storage(synchro->candidates);
						}
						else if (const auto* xyz = std::get_if<execution::XyzRequirement>(&requirement.requirement))
						{
							total += storage(xyz->candidates);
						}
						else if (const auto* link = std::get_if<execution::LinkRequirement>(&requirement.requirement))
						{
							total += storage(link->candidates);
						}

						return total;
					}
				);
			}

			return bytes;
		}
	}

	DeliveryQueue::DeliveryQueue() noexcept
		: bytes_{0},
		  acknowledged_{0},
		  offered_{false} {}

	auto DeliveryQueue::acknowledged() const noexcept -> sequence_type
	{
		return acknowledged_;
	}

	auto DeliveryQueue::sequence() const noexcept -> sequence_type
	{
		return acknowledged_ + messages_.size();
	}

	auto DeliveryQueue::full(const DeliveryLimits& limits) const noexcept -> bool
	{
		return
				messages_.size() >= limits.messages ||
				bytes_ >= limits.bytes ||
				sequence() == std::numeric_limits<sequence_type>::max();
	}

	auto DeliveryQueue::push(PlayerUpdate update) -> void
	{
		auto message = std::make_shared<const PlayerMessage>(PlayerMessage{.sequence = sequence() + 1, .update = std::move(update)});

		messages_.push_back(std::move(message));
		bytes_ += storage(*messages_.back());
	}

	auto DeliveryQueue::rebind() noexcept -> void
	{
		offered_ = false;
	}

	auto DeliveryQueue::next() noexcept -> message_type
	{
		offered_ = !messages_.empty();

		return offered_ ? messages_.front() : nullptr;
	}

	auto DeliveryQueue::acknowledge(const sequence_type sequence) noexcept -> bool
	{
		if (sequence <= acknowledged_)
		{
			return true;
		}
		if (!offered_ || sequence != messages_.front()->sequence)
		{
			return false;
		}

		bytes_ -= storage(*messages_.front());
		messages_.pop_front();
		acknowledged_ = sequence;
		offered_ = false;

		return true;
	}
}
