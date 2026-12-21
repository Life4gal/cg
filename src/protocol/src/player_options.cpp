#include <cg/protocol/fields.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		using protocol::name;
		using protocol::triggers;
		using protocol::TriggerName;

		[[nodiscard]] auto effect(const dsl::EffectRef& value) noexcept -> nlohmann::json
		{
			return
			{
					{"code", std::to_underlying(value.code)},
					{"index", value.index}
			};
		}

		[[nodiscard]] auto route(const dsl::SpecialSummonRoute& value) noexcept -> nlohmann::json
		{
			if (const auto* rule = std::get_if<dsl::SummonProcedureRef>(&value))
			{
				return
				{
						{"kind", "rule"},
						{"code", std::to_underlying(rule->code)},
						{"index", rule->index}
				};
			}

			auto result = effect(std::get<dsl::EffectRef>(value));
			result["kind"] = "effect";

			return result;
		}

		template<typename Range, typename Encode>
		[[nodiscard]] auto choices(const Range& values, Encode encode_choice) noexcept -> nlohmann::json
		{
			auto result = nlohmann::json::array();

			for (const auto& value: values)
			{
				result.push_back(encode_choice(value));
			}

			return result;
		}
	}

	auto to_json(nlohmann::json& result, const ActionContext& context) noexcept -> void
	{
		const auto requirement = [](const execution::NormalSummonRequirement& entry) noexcept -> nlohmann::json
		{
			auto sources = nlohmann::json::array();
			if (entry.sources.contains(domain::SummonMaterialSource::FIELD))
			{
				sources.push_back("field");
			}
			if (entry.sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD))
			{
				sources.push_back("opponent_field");
			}

			return {{"tributes", entry.tributes}, {"sources", std::move(sources)}};
		};
		const auto hand_card = [&](const execution::NormalSummonRequirementList& entries) noexcept -> nlohmann::json
		{
			return choices(entries, requirement);
		};

		const auto special = [](const SpecialSummonRouteView& entry) noexcept -> nlohmann::json
		{
			nlohmann::json value{{"hand_index", entry.hand_index}, {"route", route(entry.route)}, {"allow_defense", entry.allow_defense}};
			if (const auto& selection = entry.selection)
			{
				value["selection"] = {{"min", selection->min}, {"max", selection->max}, {"candidates", selection->candidates}};
			}

			return value;
		};

		result =
		{
				{"revision", std::to_string(context.id.revision)},
				{"monsters", choices(
					 context.monsters,
					 [](const ActionContext::Monster& monster) -> nlohmann::json
					 {
						 return {
								 {"card", monster.card},
								 {"summoned", monster.summoned},
								 {"position_changed", monster.position_changed},
								 {"attacked", monster.attacked},
								 {"cannot_attack", monster.cannot_attack},
								 {"direct_attack", monster.direct_attack}
						 };
					 }
				 )},
				{"activations", choices(
					 context.activations,
					 [](const action::Activate& activate)noexcept -> nlohmann::json
					 {
						 return
						 {
								 {"card", activate.card},
								 {"effect", effect(activate.effect)}
						 };
					 }
				 )},
				{"set_zones", choices(
					 context.set_zones,
					 [](const std::optional<domain::Zone> zone)noexcept -> nlohmann::json
					 {
						 return zone ? nlohmann::json(name(*zone)) : nlohmann::json(nullptr);
					 }
				 )},
				{"normal_summon_remaining", context.normal_summon_remaining},
				{"normal_summons", choices(context.normal_summons, hand_card)},
				{"special_summons", choices(context.special_summons, special)}
		};
	}

	auto to_json(nlohmann::json& result, const ActionId& id) noexcept -> void
	{
		result =
		{
				{"session", std::to_string(id.session)},
				{"revision", std::to_string(id.revision)}
		};
	}

	auto to_json(nlohmann::json& result, const DecisionId& id) noexcept -> void
	{
		result =
		{
				{"session", std::to_string(id.session)},
				{"sequence", std::to_string(id.sequence)}
		};
	}

	auto to_json(nlohmann::json& result, const CardLocation& location) noexcept -> void
	{
		result =
		{
				{"zone", name(location.zone)}
		};

		if (location.player)
		{
			result["player"] = name(*location.player);
		}
		if (location.column)
		{
			result["column"] = std::to_underlying(*location.column);
		}
		if (location.index)
		{
			result["index"] = *location.index;
		}
	}

	auto to_json(nlohmann::json& result, const PlayerDecisionView::SelectionCard& selection) noexcept -> void
	{
		if (const auto* deck = std::get_if<PlayerDecisionView::DeckCard>(&selection))
		{
			result =
			{
					{"zone", name(domain::Zone::DECK)},
					{"code", std::to_underlying(deck->code)}
			};
			return;
		}

		result = std::get<CardLocation>(selection);
	}

	auto to_json(nlohmann::json& result, const PlayerAction& candidate) noexcept -> void
	{
		result = std::visit<nlohmann::json>(
			utility::Overloaded
			{
					[](const action::AdvancePhase& advance) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "advance_phase"},
								{"destination", advance.destination ? name(*advance.destination) : "end_turn"}
						};
					},
					[](const action::NormalSummon& summon) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", summon.type == domain::NormalSummonType::SET ? "set_summon" : "normal_summon"},
								{"card", summon.card},
								{"column", std::to_underlying(summon.column)},
								{"tributes", summon.tributes}
						};
					},
					[](const action::SpecialSummon& summon) noexcept -> nlohmann::json
					{
						const auto& placement = std::get<domain::MonsterPlacement>(summon.placement);
						return
						{
								{"kind", "special_summon"},
								{"card", summon.card},
								{"route", route(summon.route)},
								{"inputs", summon.inputs},
								{"player", "self"},
								{
										"placement",
										{
												{"zone", "monster"},
												{"column", std::to_underlying(placement.column)},
												{"position", name(placement.position)}
										}
								}
						};
					},
					[](const action::FlipSummon& summon) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "flip_summon"},
								{"card", summon.card}
						};
					},
					[](const action::ChangePosition& change) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "change_position"},
								{"card", change.card},
								{"position", name(change.position)}
						};
					},
					[](const action::DeclareAttack& attack) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "declare_attack"},
								{"attacker", attack.attacker},
								{"target", attack.target ? nlohmann::json(*attack.target) : nlohmann::json(nullptr)}
						};
					},
					[](const action::Activate& activate) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "activate"},
								{"card", activate.card},
								{"effect", effect(activate.effect)}
						};
					},
					[](const action::SetSpellTrap& set) noexcept -> nlohmann::json
					{
						const auto column = domain::column_of(set.placement);
						nlohmann::json placement
						{
								{"zone", column ? "spell_trap" : "field_spell"},
								{"position", name(domain::position_of(set.placement).value())}
						};
						if (column)
						{
							placement["column"] = std::to_underlying(*column);
						}

						return
						{
								{"kind", "set_spell_trap"},
								{"card", set.card},
								{"placement", std::move(placement)}
						};
					},
			},
			candidate
		);
	}

	auto to_json(nlohmann::json& result, const PlayerDecisionView::TriggerOrderDecision::Choice& choice) noexcept -> void
	{
		const auto event = std::ranges::find(triggers, choice.event, &TriggerName::source);
		LIBASSERT_DEBUG_ASSERT(event != triggers.end());

		result =
		{
				{"source", choice.source},
				{"effect", effect(choice.effect)},
				{"event", event->name},
				{"chain_link", choice.chain_link}
		};
		if (choice.player)
		{
			result["player"] = name(*choice.player);
		}
		if (choice.amount)
		{
			result["amount"] = *choice.amount;
		}
	}

	auto to_json(nlohmann::json& result, const PlayerDecisionView::ChainResponseDecision::Choice& choice) noexcept -> void
	{
		result =
		{
				{"source", choice.source},
				{"effect", effect(choice.effect)},
				{"speed", std::to_underlying(choice.speed)}
		};
	}

	auto to_json(nlohmann::json& result, const PlayerDecisionView::AttackReplayDecision::choice_type& choice) noexcept -> void
	{
		result = std::visit<nlohmann::json>(
			utility::Overloaded{
					[](execution::CancelAttack) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "cancel"}
						};
					},
					[](execution::DirectAttack) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "direct"}
						};
					},
					[](const CardLocation& target) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "monster"},
								{"target", target}
						};
					},
			},
			choice
		);
	}

	auto to_json(nlohmann::json& result, const PlayerDecisionView& view) noexcept -> void
	{
		result = std::visit<nlohmann::json>(
			utility::Overloaded
			{
					[](const PlayerDecisionView::TriggerOrderDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "trigger_order"},
								{"optional", decision.optional},
								{"candidates", decision.candidates}
						};
					},
					[](const PlayerDecisionView::ChainResponseDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "chain_response"},
								{"length", decision.length},
								{"has_hint", decision.has_hint},
								{"speed", std::to_underlying(decision.speed)},
								{"candidates", decision.candidates}
						};
					},
					[](const PlayerDecisionView::AttackReplayDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "attack_replay"},
								{"attacker", decision.attacker},
								{"candidates", decision.candidates}
						};
					},
					[](const PlayerDecisionView::CardSelectionDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "card_selection"},
								{"min", decision.min},
								{"max", decision.max},
								{"candidates", decision.candidates}
						};
					},
					[](const PlayerDecisionView::FieldLocationDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "field_location"},
								{"card", decision.card},
								{"candidates", decision.candidates}
						};
					},
					[](const PlayerDecisionView::MonsterPositionDecision& decision) noexcept -> nlohmann::json
					{
						auto positions =
								choices(
									decision.candidates,
									[](const auto value)
									{
										return name(value);
									}
								);

						return
						{
								{"kind", "monster_position"},
								{"card", decision.card},
								{"candidates", std::move(positions)}
						};
					},
			},
			view.payload
		);

		result["id"] = view.id;
		result["player"] = name(view.player);
	}
}
