#include <cg/execution/frame.hpp>

#include <ranges>

#include <cg/state/zones.hpp>

namespace cg::execution
{
	Targets::Targets(const Group& cards) noexcept
		: cards_{cards.begin(), cards.end()} {}

	auto Targets::related() const noexcept -> Group
	{
		auto cards =
				cards_ |
				std::views::filter(&state::CardRelation::related) |
				std::views::transform(&state::CardRelation::card) |
				std::ranges::to<Group::value_type>();

		return Group{std::move(cards)};
	}

	DeckSelection::DeckSelection(const Group& selected, const domain::Player viewer) noexcept
	{
		cards_.reserve(selected.size());
		for (const auto card: selected)
		{
			if (card.get().controller() == viewer && state::zone_of(card) == domain::Zone::DECK)
			{
				cards_.push_back(Card{card, viewer});
			}
			else
			{
				cards_.emplace_back(card);
			}
		}
	}

	auto DeckSelection::cards() const noexcept -> const value_type&
	{
		return cards_;
	}

	auto DeckSelection::group() const noexcept -> Group
	{
		auto cards =
				cards_ |
				std::views::transform(&Card::value) |
				std::ranges::to<Group::value_type>();

		return Group{std::move(cards)};
	}

	auto Binding::value() const noexcept -> Value
	{
		if (const auto* targets = std::get_if<Targets>(this))
		{
			return targets->related();
		}
		if (const auto* selection = std::get_if<DeckSelection>(this))
		{
			return selection->group();
		}

		return std::get<Value>(*this);
	}

	auto Frame::find(const dsl::BindingId id) const noexcept -> const Binding*
	{
		const auto it = bindings.find(id);
		if (it == bindings.end())
		{
			return nullptr;
		}

		return &it->second;
	}

	auto Frame::find(const dsl::Expression& expression) const noexcept -> const Binding*
	{
		const auto* binding = std::get_if<dsl::BindingRef>(&expression);
		if (binding == nullptr)
		{
			return nullptr;
		}

		return find(binding->id);
	}

	auto Frame::resolve_targets() noexcept -> void
	{
		// 本环开始时排除失去关联的对象,之后脚本仍可检查由本环送墓的实例
		for (auto& binding: bindings | std::views::values)
		{
			if (const auto* targets = std::get_if<Targets>(&binding))
			{
				binding = Value{targets->related()};
			}
		}
	}
}
