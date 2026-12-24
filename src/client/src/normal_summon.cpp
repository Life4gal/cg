#include <cg/client/summon_field.hpp>

#include <algorithm>
#include <array>
#include <ranges>

namespace cg::client
{
	auto SummonField::tribute_location(const tribute_type& tribute) const noexcept -> flow::CardLocation
	{
		const auto controller = tribute.controller == domain::RelativePlayer::SELF ? player_ : domain::opponent_of(player_);

		return
		{
				.player = tribute.zone == domain::Zone::EXTRA_MONSTER ? std::nullopt : std::optional{controller},
				.zone = tribute.zone,
				.column = tribute.column,
				.index = std::nullopt,
		};
	}

	auto SummonField::can_place_normal_summon(const domain::FieldColumn column, const std::span<const tribute_type> selected) const noexcept -> bool
	{
		return execution::can_place_normal_summon(column, !empty_.contains(column), selected);
	}

	auto SummonField::can_complete_normal_summon(const requirements_type& requirements, const std::span<const tribute_type> selected) const noexcept -> bool
	{
		std::array<tribute_type, tribute_type::max_count> materials{};
		std::ranges::copy(selected, materials.begin());

		for (const auto& requirement: requirements)
		{
			if (requirement.tributes < selected.size() || requirement.tributes > pool_.size())
			{
				continue;
			}

			// 当前要求只区分数量和来源,优先补己方主怪兽区,能腾位时一定会选到
			auto count = selected.size();
			for (const auto& tribute: pool_)
			{
				if (count == requirement.tributes)
				{
					break;
				}
				if (requirement.sources.contains(*tribute.source()) && !std::ranges::contains(selected, tribute))
				{
					materials[count++] = tribute;
				}
			}

			const auto complete = std::span{materials}.first(count);
			const auto available = [this, complete](const domain::FieldColumn column) noexcept -> bool
			{
				return can_place_normal_summon(column, complete);
			};
			if (requirement.accepts(complete) && std::ranges::any_of(domain::field_columns, available))
			{
				return true;
			}
		}

		return false;
	}

	auto SummonField::normal_summon_candidates(const flow::ActionContext& actions) const noexcept -> Session::cards_type
	{
		Session::cards_type cards{};
		for (const auto [index, requirements]: actions.normal_summons | std::views::enumerate)
		{
			if (can_complete_normal_summon(requirements, {}))
			{
				cards.push_back({.player = player_, .zone = domain::Zone::HAND, .column = std::nullopt, .index = static_cast<std::size_t>(index)});
			}
		}

		return cards;
	}

	auto SummonField::update_normal_summon_choices(const requirements_type& requirements, NormalSummonDraft& draft) const noexcept -> void
	{
		draft.candidates.clear();
		draft.columns.clear();

		std::vector<tribute_type> selected{};
		for (const auto& tribute: pool_)
		{
			if (std::ranges::contains(draft.tributes, tribute_location(tribute)))
			{
				selected.push_back(tribute);
			}
		}

		// 免祭品和上级召唤可以同时成立,当前可选列与可追加祭品分别求解
		if (const auto accepts = [&selected](const execution::NormalSummonRequirement& requirement) noexcept -> bool
			{
				return requirement.accepts(selected);
			};
			std::ranges::any_of(requirements, accepts))
		{
			for (const auto column: domain::field_columns)
			{
				if (can_place_normal_summon(column, selected))
				{
					draft.columns.push_back(column);
				}
			}
		}

		for (const auto& tribute: pool_)
		{
			if (std::ranges::contains(selected, tribute))
			{
				continue;
			}

			selected.push_back(tribute);
			if (can_complete_normal_summon(requirements, selected))
			{
				draft.candidates.push_back(tribute_location(tribute));
			}
			selected.pop_back();
		}
	}
}
