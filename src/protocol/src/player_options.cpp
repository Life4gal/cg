#include <cg/protocol/fields.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::protocol
{
	[[nodiscard]] auto name(const flow::CatalogAction action) noexcept -> std::string_view
	{
		const auto entry = std::ranges::find(actions, action, &ActionName::action);
		LIBASSERT_DEBUG_ASSERT(entry != actions.end());
		return entry->name;
	}
}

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

		result =
		{
				{"revision", std::to_string(context.revision)},
				{"normal_summon_remaining", context.normal_summon_remaining},
				{"normal_summons", choices(context.normal_summons, hand_card)}
		};
	}

	auto to_json(nlohmann::json& result, const CatalogId& id) noexcept -> void
	{
		result =
		{
				{"session", std::to_string(id.session)},
				{"revision", std::to_string(id.revision)},
				{"action", name(id.action)}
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

	auto to_json(nlohmann::json& result, const PlayerActionView::Summon& summon) noexcept -> void
	{
		result =
		{
				{"card", summon.card},
				{"column", std::to_underlying(summon.column)},
				{"tributes", summon.tributes}
		};
	}

	auto to_json(nlohmann::json& result, const PlayerActionView::Candidate& candidate) noexcept -> void
	{
		result = std::visit<nlohmann::json>(
			utility::Overloaded
			{
					[](const PlayerActionView::AdvancePhase& advance) noexcept -> nlohmann::json
					{
						return
						{
								{"destination", advance.destination ? name(*advance.destination) : "end_turn"}
						};
					},
					[](const PlayerActionView::Summon& summon) noexcept -> nlohmann::json
					{
						return summon;
					},
					[](const PlayerActionView::FlipSummon& summon) noexcept -> nlohmann::json
					{
						return
						{
								{"card", summon.card}
						};
					},
					[](const PlayerActionView::ChangePosition& change) noexcept -> nlohmann::json
					{
						return
						{
								{"card", change.card},
								{"position", name(change.position)}
						};
					},
					[](const PlayerActionView::DeclareAttack& attack) noexcept -> nlohmann::json
					{
						return
						{
								{"attacker", attack.attacker},
								{"target", attack.target ? nlohmann::json(*attack.target) : nlohmann::json(nullptr)}
						};
					},
					[](const PlayerActionView::Activate& activate) noexcept -> nlohmann::json
					{
						return
						{
								{"card", activate.card},
								{"effect", effect(activate.effect)}
						};
					},
					[](const PlayerActionView::SetSpellTrap& set) noexcept -> nlohmann::json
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

	auto to_json(nlohmann::json& result, const PlayerDecisionView::AttackReplayDecision::Choice& choice) noexcept -> void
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

	auto to_json(nlohmann::json& result, const PlayerActionView& view) noexcept -> void
	{
		result =
		{
				{"id", view.id},
				{"player", name(view.player)},
				{"candidates", view.candidates},
		};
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
