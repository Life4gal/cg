#include <cg/flow/player_session.hpp>

#include <algorithm>

#include <cg/state/query.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/execution/summon/synchro_summon_rules.hpp>
#include <cg/execution/summon/xyz_summon_rules.hpp>
#include <cg/execution/summon/link_summon_rules.hpp>
#include <cg/flow/duel.hpp>
#include <cg/flow/summon/special_summon_procedure.hpp>

namespace cg::flow
{
	auto PlayerSession::special_summon_routes(const std::span<const state::reference_slot_type> hand) const noexcept -> SpecialSummonRouteViewList
	{
		const auto& duel = session_.get().duel_;
		const auto player = builder_.viewer();
		const auto& used = duel.turn_state_.limited_special_summons[std::to_underlying(player)];

		const state::Query query{duel.state()};
		const auto& interpreter = duel.executor_.interpreter();
		const auto& resolver = duel.executor_.state_resolver();

		SpecialSummonRouteViewList result{};
		for (std::size_t index = 0; index < hand.size(); ++index)
		{
			const auto card = hand[index];
			const auto code = card.get().code();
			if (!code.has_value())
			{
				continue;
			}

			const auto* script = duel.executor_.card_set().find_script(*code);
			if (script == nullptr || !resolver.effective_contains_kind(card, domain::CardType::MONSTER))
			{
				continue;
			}

			const auto project = [&](const dsl::SpecialSummonRoute& route) noexcept -> void
			{
				const auto* spec = script->find_special_summon(route);
				if (spec == nullptr || !SpecialSummonProcedure::check_script_limit(*script, route, card, query, used))
				{
					return;
				}

				SpecialSummonRouteView entry
				{
						.card =
						{
								.player = player,
								.zone = domain::Zone::HAND,
								.column = std::nullopt,
								.index = index
						},
						.route = route,
						.allow_defense = !resolver.effective_contains_subtype(card, domain::CardSubtype::LINK),
						.requirement = SpecialSummonRouteView::NoSelection{}
				};
				if (spec->inputs.empty())
				{
					if (!interpreter.bind_special_summon(route, player, card, {}))
					{
						return;
					}
				}
				else
				{
					const auto options = interpreter.special_summon_selection(*spec, player, card);
					if (!options.has_value())
					{
						return;
					}

					auto& selection = entry.requirement.emplace<SpecialSummonRouteView::HandSelection>(options->min, options->max, CardLocations{});
					for (const auto candidate: options->candidates)
					{
						const auto found = std::ranges::find(hand, candidate);
						if (found == hand.end())
						{
							return;
						}

						selection.candidates.push_back(
							{
									.player = player,
									.zone = domain::Zone::HAND,
									.column = std::nullopt,
									.index = static_cast<std::size_t>(found - hand.begin())
							}
						);
					}
				}

				result.push_back(std::move(entry));
			};

			for (std::size_t i = 0; i < script->summons.size(); ++i)
			{
				project(dsl::SummonProcedureRef{.code = *code, .index = i});
			}
			for (const auto& effect: script->effects)
			{
				project(dsl::EffectRef{.code = *code, .index = effect.index});
			}
		}

		const auto extra = query.collect_zone_card(player, domain::Zone::EXTRA_DECK);
		if (extra.empty())
		{
			return result;
		}

		const auto field = query.collect_zones_card(player, domain::monster_zones);
		for (std::size_t index = 0; index < extra.size(); ++index)
		{
			const auto card = extra[index];
			const auto code = card.get().code();
			if (
				!code.has_value() ||
				!state::is_face_down(card) ||
				card.get().controller() != player ||
				card.get().owner() != player
			)
			{
				continue;
			}

			const auto* script = duel.executor_.card_set().find_script(*code);
			if (!script)
			{
				continue;
			}

			for (std::size_t i = 0; i < script->summons.size(); ++i)
			{
				const auto& procedure = script->summons[i];
				const dsl::SummonProcedureRef route{.code = *code, .index = i};
				SpecialSummonRouteView entry
				{
						.card = {.player = player, .zone = domain::Zone::EXTRA_DECK, .column = std::nullopt, .index = index},
						.route = route,
						.allow_defense = true,
						.requirement = {}
				};

				if (const auto* synchro = std::get_if<dsl::SynchroProcedure>(&procedure))
				{
					entry.requirement = execution::SynchroSummonRules::build_requirement(card, *synchro, field, resolver, interpreter);
				}
				else if (const auto* xyz = std::get_if<dsl::XyzProcedure>(&procedure))
				{
					if (!SpecialSummonProcedure::check_script_limit(*script, route, card, query, used))
					{
						continue;
					}

					entry.requirement = execution::XyzSummonRules::build_requirement(card, *xyz, field, resolver, interpreter);
				}
				else if (const auto* link = std::get_if<dsl::LinkProcedure>(&procedure))
				{
					entry.allow_defense = false;
					entry.requirement = execution::LinkSummonRules::build_requirement(card, *link, field, resolver, interpreter);
				}
				else
				{
					continue;
				}

				result.push_back(std::move(entry));
			}
		}

		return result;
	}
}
