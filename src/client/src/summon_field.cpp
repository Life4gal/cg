#include <cg/client/summon_field.hpp>

#include <algorithm>

namespace cg::client
{
	SummonField::SummonField(const flow::PlayerView& view) noexcept
		: player_{view.viewer},
		  occupied_{flow::extra_summon_field(view)},
		  links_{player_}
	{
		for (const auto& slot: view.field)
		{
			if (!slot.column || (slot.zone != domain::Zone::MONSTER && slot.zone != domain::Zone::EXTRA_MONSTER))
			{
				continue;
			}

			if (!slot.card)
			{
				if (slot.player == player_ && slot.zone == domain::Zone::MONSTER && std::ranges::contains(domain::field_columns, *slot.column))
				{
					empty_.add_with(*slot.column);
				}

				continue;
			}

			const flow::CardLocation location
			{
					.player = slot.player,
					.zone = slot.zone,
					.column = slot.column,
					.index = std::nullopt
			};
			if (const auto position = location.monster_slot(slot.card->controller))
			{
				links_.add(*position, slot.card->controller, slot.link_marker);
			}

			const tribute_type tribute
			{
					.controller = slot.card->controller == player_ ? domain::RelativePlayer::SELF : domain::RelativePlayer::OPPONENT,
					.zone = slot.zone,
					.column = slot.column,
			};
			if (tribute.source().has_value() && pool_.size() < tribute_type::max_count && !std::ranges::contains(pool_, tribute))
			{
				pool_.push_back(tribute);
			}
		}

		std::ranges::sort(pool_);
	}
}
