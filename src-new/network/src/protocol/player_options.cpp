#include <cg/network/protocol/fields.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::network::protocol
{
	namespace
	{
		[[nodiscard]] auto location(const flow::CardLocation& value) noexcept -> nlohmann::json
		{
			nlohmann::json result{{"zone", name(value.zone)}};

			if (value.player)
			{
				result["player"] = name(*value.player);
			}
			if (value.column)
			{
				result["column"] = std::to_underlying(*value.column);
			}
			if (value.index)
			{
				result["index"] = *value.index;
			}

			return result;
		}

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

		[[nodiscard]] auto candidate(const flow::PlayerActionView::Candidate& value) noexcept -> nlohmann::json
		{
			return std::visit<nlohmann::json>(
				utility::Overloaded
				{
						[](const flow::PlayerActionView::AdvancePhase&) noexcept -> nlohmann::json
						{
							return nlohmann::json::object();
						},
						[](const flow::PlayerActionView::Summon& summon) noexcept -> nlohmann::json
						{
							return
							{
									{"card", location(summon.card)},
									{"column", std::to_underlying(summon.column)},
									{"tributes", choices(summon.tributes, location)}
							};
						},
						[](const flow::PlayerActionView::FlipSummon& summon) noexcept -> nlohmann::json
						{
							return
							{
									{"card", location(summon.card)}
							};
						},
						[](const flow::PlayerActionView::ChangePosition& change) noexcept -> nlohmann::json
						{
							return
							{
									{"card", location(change.card)},
									{"position", name(change.position)}
							};
						},
						[](const flow::PlayerActionView::DeclareAttack& attack) noexcept -> nlohmann::json
						{
							return
							{
									{"attacker", location(attack.attacker)},
									{"target", attack.target ? location(*attack.target) : nlohmann::json(nullptr)}
							};
						},
						[](const flow::PlayerActionView::Activate& activate) noexcept -> nlohmann::json
						{
							return
							{
									{"card", location(activate.card)},
									{"effect", effect(activate.effect)}
							};
						},
						[](const flow::PlayerActionView::SetSpellTrap& set) noexcept -> nlohmann::json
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
									{"card", location(set.card)},
									{"placement", std::move(placement)}
							};
						},
				},
				value
			);
		}

		[[nodiscard]] auto replay_choice(const flow::PlayerDecisionView::AttackReplayDecision::Choice& choice) noexcept -> nlohmann::json
		{
			return std::visit<nlohmann::json>(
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
						[](const flow::CardLocation& target) noexcept -> nlohmann::json
						{
							return
							{
									{"kind", "monster"},
									{"target", location(target)}
							};
						},
				},
				choice
			);
		}
	}

	auto encode(const flow::PlayerActionView& view) noexcept -> nlohmann::json
	{
		const auto action = std::ranges::find(actions, view.id.action, &ActionName::action);
		LIBASSERT_DEBUG_ASSERT(action != actions.end());

		return
		{
				{
						"id",
						{
								{"session", std::to_string(view.id.session)},
								{"revision", std::to_string(view.id.revision)},
								{"action", action->name}
						}
				},
				{"player", name(view.player)},
				{"candidates", choices(view.candidates, candidate)},
		};
	}

	auto encode(const flow::PlayerDecisionView& view) noexcept -> nlohmann::json
	{
		auto result = std::visit<nlohmann::json>(
			utility::Overloaded
			{
					[](const flow::PlayerDecisionView::ChainResponseDecision& decision) noexcept -> nlohmann::json
					{
						auto candidates =
								choices(
									decision.candidates,
									[](const auto& choice) noexcept -> nlohmann::json
									{
										return
										{
												{"source", location(choice.source)},
												{"effect", effect(choice.effect)},
												{"speed", std::to_underlying(choice.speed)}
										};
									}
								);

						return
						{
								{"kind", "chain_response"},
								{"length", decision.length},
								{"speed", std::to_underlying(decision.speed)},
								{"candidates", std::move(candidates)}
						};
					},
					[](const flow::PlayerDecisionView::AttackReplayDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "attack_replay"},
								{"attacker", location(decision.attacker)},
								{"candidates", choices(decision.candidates, replay_choice)}
						};
					},
					[](const flow::PlayerDecisionView::CardSelectionDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "card_selection"},
								{"min", decision.min},
								{"max", decision.max},
								{"candidates", choices(decision.candidates, location)}
						};
					},
					[](const flow::PlayerDecisionView::DeckSelectionDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "deck_selection"},
								{"min", decision.min},
								{"max", decision.max},
								{"candidates", decision.candidates}
						};
					},
					[](const flow::PlayerDecisionView::MonsterLocationDecision& decision) noexcept -> nlohmann::json
					{
						auto columns =
								choices(
									decision.candidates,
									[](const auto& value)
									{
										return std::to_underlying(value.column);
									}
								);

						return
						{
								{"kind", "monster_location"},
								{"card", location(decision.card)},
								{"candidates", std::move(columns)}
						};
					},
					[](const flow::PlayerDecisionView::MonsterPositionDecision& decision) noexcept -> nlohmann::json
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
								{"card", location(decision.card)},
								{"candidates", std::move(positions)}
						};
					},
			},
			view.payload
		);

		result["id"] =
		{
				{"session", std::to_string(view.id.session)},
				{"sequence", std::to_string(view.id.sequence)}
		};
		result["player"] = name(view.player);

		return result;
	}
}
