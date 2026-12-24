#include <cg/client/summon_field.hpp>

#include <algorithm>

namespace cg::client
{
	auto SummonField::link_choices(const execution::LinkRequirement& requirement, SpecialSummonDraft* draft) const noexcept -> bool
	{
		const auto& candidates = requirement.candidates;
		if (candidates.size() > domain::total_field_columns + domain::total_extra_columns)
		{
			return false;
		}

		// 至多七格,枚举包含已选项的子集,相同素材的不同贡献分配只算一次
		std::size_t selected = 0;
		if (draft)
		{
			for (const auto& card: draft->selected)
			{
				const auto slot = card.monster_slot(player_);
				if (!slot.has_value())
				{
					return false;
				}

				const auto it = std::ranges::find(candidates, *slot);
				if (it == candidates.end())
				{
					return false;
				}

				selected |= 1uz << (it - candidates.begin());
			}
		}

		std::size_t available = 0;
		execution::LinkField::locations_type group{};
		for (auto mask = selected; mask < (1uz << candidates.size()); ++mask)
		{
			if ((mask & selected) != selected)
			{
				continue;
			}

			group.clear();
			for (std::size_t i = 0; i < candidates.size(); ++i)
			{
				if (mask & (1uz << i))
				{
					group.push_back(candidates[i]);
				}
			}

			if (!requirement.accepts(links_, group))
			{
				continue;
			}

			auto destinations = links_.destinations(group, requirement.target);
			if (destinations.empty())
			{
				continue;
			}

			if (!draft)
			{
				return true;
			}

			// 成组后仍可加选,多移走一只可能同时改变箭头与共享格的可用性
			if (mask == selected)
			{
				draft->destinations = std::move(destinations);
			}

			available |= mask & ~selected;
		}

		if (!draft)
		{
			return false;
		}

		for (std::size_t i = 0; i < candidates.size(); ++i)
		{
			if (available & (1uz << i))
			{
				draft->candidates.push_back(flow::CardLocation::monster(player_, candidates[i]));
			}
		}

		return available != 0 || !draft->destinations.empty();
	}

	auto SummonField::can_special_summon(const flow::SpecialSummonRouteView& route) const noexcept -> bool
	{
		if (const auto* synchro = std::get_if<execution::SynchroRequirement>(&route.requirement))
		{
			return synchro->can_complete(occupied_, {});
		}
		if (const auto* xyz = std::get_if<execution::XyzRequirement>(&route.requirement))
		{
			return xyz->can_complete({});
		}
		if (const auto* link = std::get_if<execution::LinkRequirement>(&route.requirement))
		{
			return link_choices(*link, nullptr);
		}

		const auto* selection = std::get_if<flow::SpecialSummonRouteView::HandSelection>(&route.requirement);
		return !empty_.empty() && (!selection || selection->candidates.size() >= selection->min);
	}

	auto SummonField::special_summon_candidates(const flow::ActionContext& actions) const noexcept -> Session::cards_type
	{
		Session::cards_type result;
		// 按完整来源位置合并同一实例的多条路线,额外卡组中同名的不同实例仍可分别点选
		for (const auto& route: actions.special_summons)
		{
			if (!std::ranges::contains(result, route.card) && can_special_summon(route))
			{
				result.push_back(route.card);
			}
		}

		return result;
	}

	auto SummonField::update_special_summon_choices(SpecialSummonDraft& draft) const noexcept -> void
	{
		const auto& route = draft.routes[*draft.route];

		if (const auto* link = std::get_if<execution::LinkRequirement>(&route.requirement))
		{
			link_choices(*link, &draft);
			return;
		}

		if (
			std::holds_alternative<execution::SynchroRequirement>(route.requirement) ||
			std::holds_alternative<execution::XyzRequirement>(route.requirement)
		)
		{
			std::vector<domain::AnyMonsterLocation> selected;
			for (const auto& card: draft.selected)
			{
				selected.push_back(*card.monster_slot(player_));
			}

			const auto* synchro = std::get_if<execution::SynchroRequirement>(&route.requirement);
			const auto* xyz = std::get_if<execution::XyzRequirement>(&route.requirement);

			if (synchro ? synchro->accepts(selected) : xyz->accepts(selected))
			{
				draft.destinations = occupied_.destinations(selected);
				return;
			}

			// 临时加入一格,只向玩家展示选中后仍能完成整组的候选
			const auto offer = [&](const domain::AnyMonsterLocation& slot) noexcept -> void
			{
				selected.push_back(slot);
				if (synchro ? synchro->can_complete(occupied_, selected) : xyz->can_complete(selected))
				{
					draft.candidates.push_back(flow::CardLocation::monster(player_, slot));
				}
				selected.pop_back();
			};
			if (synchro)
			{
				for (const auto& candidate: synchro->candidates)
				{
					offer(candidate.location);
				}
			}
			else
			{
				for (const auto& slot: xyz->candidates)
				{
					offer(slot);
				}
			}

			return;
		}

		if (const auto* selection = std::get_if<flow::SpecialSummonRouteView::HandSelection>(&route.requirement))
		{
			if (draft.selected.size() < selection->max)
			{
				for (const auto& card: selection->candidates)
				{
					if (!std::ranges::contains(draft.selected, card))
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

		for (const auto column: domain::field_columns)
		{
			if (empty_.contains(column))
			{
				draft.destinations.emplace_back(domain::MonsterLocation{column});
			}
		}
	}

	auto Session::refresh_special_summon_choices(SpecialSummonDraft& draft) const noexcept -> void
	{
		draft.candidates.clear();
		draft.destinations.clear();
		draft.destination.reset();
		draft.positions.clear();
		draft.position.reset();

		if (draft.route)
		{
			SummonField{current_->view}.update_special_summon_choices(draft);
		}
	}

	auto Session::special_summon_candidates() const noexcept -> const cards_type&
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
		for (const SummonField field{current_->view};
		     const auto& route: current_->actions->special_summons)
		{
			if (route.card == card && field.can_special_summon(route))
			{
				draft.routes.push_back(route);
			}
		}
		if (draft.routes.size() == 1)
		{
			draft.route = 0;
			refresh_special_summon_choices(draft);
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

		// index 只在当前草稿的可行路线中有效,提交时使用对应的脚本引用
		draft->route = index;
		draft->selected.clear();
		refresh_special_summon_choices(*draft);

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
			if (found == selected.begin() && std::holds_alternative<execution::SynchroRequirement>(draft->routes[*draft->route].requirement))
			{
				// 重新选调整时,原非调整不再有可行性保证
				selected.clear();
			}
			else
			{
				selected.erase(found);
			}
		}
		else if (std::ranges::contains(draft->candidates, card))
		{
			selected.push_back(card);
		}
		else
		{
			return false;
		}

		refresh_special_summon_choices(*draft);
		return true;
	}

	auto Session::select_destination(const domain::AnyMonsterLocation slot) noexcept -> bool
	{
		auto* special = std::get_if<SpecialSummonDraft>(&draft_);
		if (submitting() || !special || !std::ranges::contains(special->destinations, slot))
		{
			return false;
		}

		special->destination = slot;
		special->position.reset();
		special->positions = {domain::Position::FACE_UP_ATTACK};
		if (special->routes[*special->route].allow_defense)
		{
			special->positions.push_back(domain::Position::FACE_UP_DEFENSE);
		}
		else if (std::holds_alternative<execution::LinkRequirement>(special->routes[*special->route].requirement))
		{
			special->position = domain::Position::FACE_UP_ATTACK;
		}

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
