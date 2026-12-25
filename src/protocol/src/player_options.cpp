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

		[[nodiscard]] auto material_slots(const std::vector<domain::AnyMonsterLocation>& candidates) noexcept -> nlohmann::json
		{
			return choices(
				candidates,
				[](const domain::AnyMonsterLocation& slot) noexcept -> nlohmann::json
				{
					return
					{
							{"zone", name(domain::zone_of(slot))},
							{"column", std::to_underlying(*domain::column_of(slot))}
					};
				}
			);
		}

		[[nodiscard]] auto synchro_input(const execution::SynchroRequirement& synchro) noexcept -> nlohmann::json
		{
			nlohmann::json input;

			input["level"] = synchro.level;
			input["min"] = synchro.min_non_tuners;
			if (synchro.max_non_tuners)
			{
				input["max"] = *synchro.max_non_tuners;
			}
			input["candidates"] = choices(
				synchro.candidates,
				[](const execution::SynchroCandidate& candidate) noexcept -> nlohmann::json
				{
					return {
							{"zone", name(domain::zone_of(candidate.location))},
							{"column", std::to_underlying(*domain::column_of(candidate.location))},
							{"level", candidate.level},
							{"tuner", candidate.tuner}
					};
				}
			);

			return input;
		}

		[[nodiscard]] auto xyz_input(const execution::XyzRequirement& xyz) noexcept -> nlohmann::json
		{
			return
			{
					{"overlay", xyz.overlay},
					{"count", xyz.count},
					{"candidates", material_slots(xyz.candidates)}
			};
		}

		[[nodiscard]] auto link_input(const execution::LinkRequirement& link) noexcept -> nlohmann::json
		{
			return
			{
					{"target", protocol::markers(link.target)},
					{"min", link.min_materials},
					{"max", link.max_materials},
					{"candidates", material_slots(link.candidates)}
			};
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
			nlohmann::json value
			{
					{"card", entry.card},
					{"route", route(entry.route)},
					{"allow_defense", entry.allow_defense}
			};

			if (const auto* selection = std::get_if<SpecialSummonRouteView::HandSelection>(&entry.requirement))
			{
				value["selection"] =
				{
						{"min", selection->min},
						{"max", selection->max},
						{"candidates", selection->candidates}
				};
			}

			if (const auto* synchro = std::get_if<execution::SynchroRequirement>(&entry.requirement))
			{
				value["synchro"] = synchro_input(*synchro);
			}
			else if (const auto* xyz = std::get_if<execution::XyzRequirement>(&entry.requirement))
			{
				value["xyz"] = xyz_input(*xyz);
			}
			else if (const auto* link = std::get_if<execution::LinkRequirement>(&entry.requirement))
			{
				value["link"] = link_input(*link);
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
						nlohmann::json value
						{
								{"kind", "special_summon"},
								{"card", summon.card},
								{"route", route(summon.route)},
								{"player", "self"},
								{
										"placement",
										{
												{"zone", name(domain::zone_of(summon.placement))},
												{"column", std::to_underlying(*domain::column_of(summon.placement))},
												{"position", name(*domain::position_of(summon.placement))}
										}
								}
						};

						if (const auto* materials = std::get_if<action::SpecialSummon::synchro_materials_type>(&summon.parameters))
						{
							value["synchro"] =
							{
									{"tuner", materials->tuner},
									{"non_tuners", materials->non_tuners}
							};
						}
						else if (const auto* xyz = std::get_if<action::SpecialSummon::xyz_materials_type>(&summon.parameters))
						{
							value["xyz"] = xyz->cards;
						}
						else if (const auto* link = std::get_if<action::SpecialSummon::link_materials_type>(&summon.parameters))
						{
							value["link"] = link->cards;
						}
						else
						{
							value["inputs"] = std::get<action::SpecialSummon::inputs_type>(summon.parameters).groups;
						}

						return value;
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
					[](const PlayerDecisionView::OverlaySelectionDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "overlay_selection"},
								{"host", decision.host}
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
					[](const PlayerDecisionView::SynchroMaterialDecision& decision) noexcept -> nlohmann::json
					{
						const auto& selection = decision.selection;
						const auto column = [](const auto value) noexcept
						{
							return std::to_underlying(value);
						};

						return
						{
								{"kind", "synchro_material"},
								{"card", decision.card},
								{"required", selection.required},
								{"synchro", synchro_input(selection.requirement)},
								{"main", choices(selection.field.main, column)},
								{"own_extra", choices(selection.field.own_extra, column)},
								{"other_extra", choices(selection.field.other_extra, column)}
						};
					},
					[](const PlayerDecisionView::XyzProcedureDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "xyz_procedure"},
								{"card", decision.card},
								{"candidates", choices(decision.candidates, xyz_input)}
						};
					},
					[](const PlayerDecisionView::XyzMaterialDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "xyz_material"},
								{"card", decision.card},
								{"xyz", xyz_input(decision.selection.requirement)}
						};
					},
					[](const PlayerDecisionView::LinkMaterialDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "link_material"},
								{"card", decision.card},
								{"required", decision.selection.required},
								{"link", link_input(decision.selection.requirement)}
						};
					},
			},
			view.payload
		);

		result["id"] = view.id;
		result["player"] = name(view.player);
	}
}
