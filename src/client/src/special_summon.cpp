#include <cg/client/normal_summon.hpp>

#include <algorithm>

namespace cg::client
{
	namespace
	{
		[[nodiscard]] auto hand_card(const domain::Player player, const std::size_t index) noexcept -> flow::CardLocation
		{
			return {.player = player, .zone = domain::Zone::HAND, .column = std::nullopt, .index = index};
		}

		[[nodiscard]] auto has_enough_candidates(const flow::SpecialSummonRouteView& requirement) noexcept -> bool
		{
			const auto& selection = requirement.selection;
			return !selection || selection->candidates.size() >= selection->min;
		}
	}

	auto SummonField::special_summonable(const flow::ActionContext& actions) const noexcept -> Session::cards_type
	{
		Session::cards_type result;
		if (actions.special_summons.empty() || empty_.empty())
		{
			return result;
		}

		for (const auto& route: actions.special_summons)
		{
			if (const auto card = hand_card(player_, route.hand_index);
				has_enough_candidates(route) && !std::ranges::contains(result, card))
			{
				result.push_back(card);
			}
		}

		return result;
	}

	auto Session::refresh_special_choices(SpecialSummonDraft& draft) const noexcept -> void
	{
		draft.candidates.clear();
		draft.columns.clear();
		draft.column.reset();
		draft.positions.clear();
		draft.position.reset();

		if (!draft.route)
		{
			return;
		}

		const auto& requirement = draft.routes[*draft.route];
		if (const auto& selection = requirement.selection)
		{
			if (draft.selected.size() < selection->max)
			{
				for (const auto index: selection->candidates)
				{
					if (const auto card = hand_card(player_, index);
						!std::ranges::contains(draft.selected, card))
					{
						draft.candidates.push_back(card);
					}
				}
			}

			if (draft.selected.size() < selection->min)
			{
				return;
			}
		}

		draft.columns = SummonField{current_->view}.empty_columns();
	}

	auto Session::special_summonable() const noexcept -> const cards_type&
	{
		return special_summonable_;
	}

	auto Session::special_summon_draft() const noexcept -> const SpecialSummonDraft*
	{
		return std::get_if<SpecialSummonDraft>(&draft_);
	}

	auto Session::begin_special_summon(const flow::CardLocation& card) noexcept -> bool
	{
		if (submitting() || !std::ranges::contains(special_summonable_, card))
		{
			return false;
		}

		SpecialSummonDraft draft{};
		draft.card = card;
		for (const auto& route: current_->actions->special_summons)
		{
			if (route.hand_index == card.index && has_enough_candidates(route))
			{
				draft.routes.push_back(route);
			}
		}
		if (draft.routes.size() == 1)
		{
			draft.route = 0;
			refresh_special_choices(draft);
		}
		draft_ = std::move(draft);

		return true;
	}

	auto Session::select_route(const std::size_t index) noexcept -> bool
	{
		auto* draft = std::get_if<SpecialSummonDraft>(&draft_);
		if (submitting() || !draft || index >= draft->routes.size())
		{
			return false;
		}

		draft->route = index;
		draft->selected.clear();
		refresh_special_choices(*draft);

		return true;
	}

	auto Session::toggle_input(const flow::CardLocation& card) noexcept -> bool
	{
		auto* draft = std::get_if<SpecialSummonDraft>(&draft_);
		if (submitting() || !draft)
		{
			return false;
		}

		auto& selected = draft->selected;
		if (const auto found = std::ranges::find(selected, card);
			found != selected.end())
		{
			selected.erase(found);
		}
		else if (std::ranges::contains(draft->candidates, card))
		{
			selected.push_back(card);
		}
		else
		{
			return false;
		}
		refresh_special_choices(*draft);

		return true;
	}

	auto Session::select_position(const domain::Position position) noexcept -> bool
	{
		auto* draft = std::get_if<SpecialSummonDraft>(&draft_);
		if (submitting() || !draft || !std::ranges::contains(draft->positions, position))
		{
			return false;
		}
		draft->position = position;

		return true;
	}
}
