#include <cg/client/session.hpp>

#include <algorithm>

namespace cg::client
{
	namespace
	{
		using choices_type = std::vector<flow::PlayerAction>;

		auto attacks(const flow::PlayerView& view, const flow::ActionContext& context, choices_type& choices) noexcept -> void
		{
			flow::CardLocations targets;
			for (const auto& slot: view.field)
			{
				if (domain::monster_zones.contains(slot.zone) && slot.card && slot.card->controller != view.viewer)
				{
					targets.push_back({.player = slot.player, .zone = slot.zone, .column = slot.column, .index = std::nullopt});
				}
			}
			for (const auto& monster: context.monsters)
			{
				const auto* card = view.card_at(monster.card);
				if (monster.attacked || monster.cannot_attack || !card || card->position != domain::Position::FACE_UP_ATTACK)
				{
					continue;
				}

				if (targets.empty() || monster.direct_attack)
				{
					choices.emplace_back(flow::action::DeclareAttack{.attacker = monster.card, .target = std::nullopt});
				}
				for (const auto& target: targets)
				{
					choices.emplace_back(flow::action::DeclareAttack{.attacker = monster.card, .target = target});
				}
			}
		}

		auto positions(const flow::PlayerView& view, const flow::ActionContext& context, choices_type& choices) noexcept -> void
		{
			using enum domain::Position;

			for (const auto& monster: context.monsters)
			{
				const auto* card = view.card_at(monster.card);
				if (
					!domain::monster_zones.contains(monster.card.zone) ||
					monster.summoned ||
					!card ||
					!card->position.has_value()
				)
				{
					continue;
				}

				if (
					std::ranges::any_of(
						view.field,
						[&](const flow::PlayerView::FieldSlot& slot) noexcept -> bool
						{
							return slot.card.has_value() && &*slot.card == card && !slot.link_marker.empty();
						}
					)
				)
				{
					continue;
				}

				if (card->position == FACE_DOWN_DEFENSE)
				{
					choices.emplace_back(flow::action::FlipSummon{monster.card});
				}
				else if (!monster.position_changed && !monster.attacked)
				{
					const auto position = card->position == FACE_UP_ATTACK ? FACE_UP_DEFENSE : FACE_UP_ATTACK;
					choices.emplace_back(flow::action::ChangePosition{.card = monster.card, .position = position});
				}
			}
		}

		auto backrow(const flow::PlayerView& view, const flow::ActionContext& context, choices_type& choices) noexcept -> void
		{
			for (std::size_t index = 0; index < context.set_zones.size(); ++index)
			{
				const auto zone = context.set_zones[index];
				if (!zone)
				{
					continue;
				}

				const flow::CardLocation hand{.player = view.viewer, .zone = domain::Zone::HAND, .column = std::nullopt, .index = index};
				for (const auto& slot: view.field)
				{
					if (slot.player != view.viewer || slot.zone != zone || slot.card)
					{
						continue;
					}

					constexpr auto down = domain::Position::FACE_DOWN_DEFENSE;
					if (slot.zone == domain::Zone::FIELD_SPELL)
					{
						choices.emplace_back(flow::action::SetSpellTrap{.card = hand, .placement = domain::FieldSpellPlacement{down}});
					}
					else if (slot.column)
					{
						choices.emplace_back(flow::action::SetSpellTrap{.card = hand, .placement = domain::SpellTrapPlacement{.column = *slot.column, .position = down}});
					}
				}
			}
		}
	}

	auto Session::refresh_actions() noexcept -> void
	{
		choices_.clear();
		if (!current_->actions)
		{
			return;
		}

		const auto& view = current_->view;
		const auto& context = *current_->actions;
		if (view.phase == domain::Phase::END)
		{
			choices_.emplace_back(flow::action::AdvancePhase{std::nullopt});
		}
		for (const auto destination: domain::next_phases(view.turn_id, view.phase))
		{
			choices_.emplace_back(flow::action::AdvancePhase{destination});
		}

		if (view.phase == domain::Phase::BATTLE)
		{
			attacks(view, context, choices_);
		}

		if (domain::is_main_phase(view.phase))
		{
			positions(view, context, choices_);
			choices_.append_range(context.activations);
			backrow(view, context, choices_);
		}
	}

	auto Session::submit(flow::PlayerAction action) noexcept -> ActionRequest
	{
		submitting_ = next_request_;
		next_request_ += 1;

		return {.request = *submitting_, .id = current_->actions->id, .action = std::move(action)};
	}
}
