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

		class TriggerName
		{
		public:
			dsl::TriggerSource source;
			std::string_view name;
		};

		// 事件和期间使用独立的协议名称,避免阶段和步骤中的同名项产生歧义
		constexpr std::array triggers
		{
				TriggerName{.source = domain::EventCode::NORMAL_SUMMON_DECLARED, .name = "normal_summon_declared"},
				TriggerName{.source = domain::EventCode::NORMAL_SUMMON_NEGATED, .name = "normal_summon_negated"},
				TriggerName{.source = domain::EventCode::NORMAL_SUMMON_SUCCESS, .name = "normal_summon_success"},
				TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_DECLARED, .name = "special_summon_declared"},
				TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_NEGATED, .name = "special_summon_negated"},
				TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_SUCCESS, .name = "special_summon_success"},
				TriggerName{.source = domain::EventCode::FLIP_SUMMON_DECLARED, .name = "flip_summon_declared"},
				TriggerName{.source = domain::EventCode::FLIP_SUMMON_NEGATED, .name = "flip_summon_negated"},
				TriggerName{.source = domain::EventCode::FLIP_SUMMON_SUCCESS, .name = "flip_summon_success"},
				TriggerName{.source = domain::EventCode::FLIP, .name = "flip"},
				TriggerName{.source = domain::EventCode::ATTACK_DECLARED, .name = "attack_declared"},
				TriggerName{.source = domain::EventCode::BATTLE_DESTROYED, .name = "battle_destroyed"},
				TriggerName{.source = domain::EventCode::BATTLE_DAMAGE, .name = "battle_damage"},
				TriggerName{.source = domain::EventCode::DESTROYED, .name = "destroyed"},
				TriggerName{.source = domain::EventCode::EFFECT_DESTROYED, .name = "effect_destroyed"},
				TriggerName{.source = domain::EventCode::SENT_TO_GRAVEYARD, .name = "sent_to_graveyard"},
				TriggerName{.source = domain::EventCode::BANISHED, .name = "banished"},
				TriggerName{.source = domain::EventCode::RETURNED_TO_HAND, .name = "returned_to_hand"},
				TriggerName{.source = domain::EventCode::RETURNED_TO_DECK, .name = "returned_to_deck"},
				TriggerName{.source = domain::EventCode::SENT_TO_EXTRA_DECK, .name = "sent_to_extra_deck"},
				TriggerName{.source = domain::EventCode::LEFT_FIELD, .name = "left_field"},
				TriggerName{.source = domain::EventCode::EQUIPPED, .name = "equipped"},
				TriggerName{.source = domain::EventCode::CARD_DRAWN, .name = "card_drawn"},
				TriggerName{.source = domain::EventCode::MONSTER_SET, .name = "monster_set"},
				TriggerName{.source = domain::EventCode::SPELL_TRAP_SET, .name = "spell_trap_set"},
				TriggerName{.source = domain::EventCode::POSITION_CHANGED, .name = "position_changed"},
				TriggerName{.source = domain::EventCode::RELEASED, .name = "released"},
				TriggerName{.source = domain::EventCode::DISCARDED, .name = "discarded"},
				TriggerName{.source = domain::EventCode::EFFECT_DAMAGE, .name = "effect_damage"},
				TriggerName{.source = domain::EventCode::RECOVERED, .name = "recovered"},
				TriggerName{.source = domain::EventCode::CHAINING, .name = "chaining"},
				TriggerName{.source = domain::EventCode::CHAIN_SOLVED, .name = "chain_solved"},
				TriggerName{.source = domain::EventCode::PHASE_STARTED, .name = "phase_started"},

				TriggerName{.source = dsl::PeriodRef{domain::Phase::DRAW}, .name = "phase_draw"},
				TriggerName{.source = dsl::PeriodRef{domain::Phase::STANDBY}, .name = "phase_standby"},
				TriggerName{.source = dsl::PeriodRef{domain::Phase::MAIN_1}, .name = "phase_main_1"},
				TriggerName{.source = dsl::PeriodRef{domain::Phase::BATTLE}, .name = "phase_battle"},
				TriggerName{.source = dsl::PeriodRef{domain::Phase::MAIN_2}, .name = "phase_main_2"},
				TriggerName{.source = dsl::PeriodRef{domain::Phase::END}, .name = "phase_end"},

				TriggerName{.source = dsl::PeriodRef{domain::BattleStep::START}, .name = "battle_step_start"},
				TriggerName{.source = dsl::PeriodRef{domain::BattleStep::BATTLE}, .name = "battle_step_battle"},
				TriggerName{.source = dsl::PeriodRef{domain::BattleStep::DAMAGE}, .name = "battle_step_damage"},
				TriggerName{.source = dsl::PeriodRef{domain::BattleStep::END}, .name = "battle_step_end"},
				TriggerName{.source = dsl::PeriodRef{domain::DamageStep::START}, .name = "damage_step_start"},
				TriggerName{.source = dsl::PeriodRef{domain::DamageStep::BEFORE_CALCULATION}, .name = "damage_step_before_calculation"},
				TriggerName{.source = dsl::PeriodRef{domain::DamageStep::PERFORM_CALCULATION}, .name = "damage_step_perform_calculation"},
				TriggerName{.source = dsl::PeriodRef{domain::DamageStep::AFTER_CALCULATION}, .name = "damage_step_after_calculation"},
				TriggerName{.source = dsl::PeriodRef{domain::DamageStep::END}, .name = "damage_step_end"},
		};

		static_assert(
			triggers.size() ==
			magic_enum::enum_count<domain::EventCode>() +
			magic_enum::enum_count<domain::Phase>() +
			magic_enum::enum_count<domain::BattleStep>() +
			magic_enum::enum_count<domain::DamageStep>()
		);

		[[nodiscard]] auto trigger_choice(const flow::PlayerDecisionView::TriggerOrderDecision::Choice& choice) noexcept -> nlohmann::json
		{
			const auto event = std::ranges::find(triggers, choice.event, &TriggerName::source);
			LIBASSERT_DEBUG_ASSERT(event != triggers.end());

			nlohmann::json result
			{
					{"source", location(choice.source)},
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

			return result;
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
					[](const flow::PlayerDecisionView::TriggerOrderDecision& decision) noexcept -> nlohmann::json
					{
						return
						{
								{"kind", "trigger_order"},
								{"optional", decision.optional},
								{"candidates", choices(decision.candidates, trigger_choice)}
						};
					},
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
