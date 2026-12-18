#include <cg/execution/value.hpp>

#include <cg/state/zones.hpp>

namespace cg::execution
{
	Card::Card(const value_type card, const domain::Player viewer) noexcept
		: relation_{card},
		  viewer_{viewer} {}

	Card::Card(const value_type card) noexcept
		: relation_{card} {}

	auto Card::reveals_deck_card(const domain::Player viewer) const noexcept -> bool
	{
		const auto& instance = relation_.card().get();

		return
				viewer_ == viewer && relation_.related() &&
				instance.controller() == viewer &&
				state::zone_of(instance) == domain::Zone::DECK;
	}

	Card::operator value_type() const noexcept
	{
		return relation_.card();
	}

	Card::operator value_type::type&() const noexcept
	{
		return relation_.card().get();
	}

	auto Card::value() const noexcept -> value_type
	{
		return *this;
	}

	auto Card::instance() const noexcept -> value_type::type&
	{
		return *this;
	}

	auto Card::operator==(const Card& other) const noexcept -> bool
	{
		return relation_.card() == other.relation_.card();
	}
}
