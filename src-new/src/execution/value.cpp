#include <cg/execution/value.hpp>

#include <ranges>

namespace cg::execution
{
	auto Card::operator==(const Card& other) const noexcept -> bool
	{
		return value_ == other.value_;
	}

	Targets::Targets(const Group& cards) noexcept
	{
		cards_.reserve(cards.size());
		for (const auto card: cards)
		{
			cards_.emplace_back(card);
		}
	}

	auto Targets::related() const noexcept -> Group
	{
		auto cards =
				cards_ |
				std::views::filter(&state::CardRelation::related) |
				std::views::transform(&state::CardRelation::card) |
				std::ranges::to<Group::value_type>();

		return Group{std::move(cards)};
	}
}
