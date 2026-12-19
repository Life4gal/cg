#include <cg/network/protocol/fields.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		using network::protocol::name;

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
	}

	auto to_json(nlohmann::json& result, const CatalogId& id) noexcept -> void
	{
		const auto action = std::ranges::find(network::protocol::actions, id.action, &network::protocol::ActionName::action);
		LIBASSERT_DEBUG_ASSERT(action != network::protocol::actions.end());

		result =
		{
				{"session", std::to_string(id.session)},
				{"revision", std::to_string(id.revision)},
				{"action", action->name}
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
						return
						{
								{"card", summon.card},
								{"column", std::to_underlying(summon.column)},
								{"tributes", summon.tributes}
						};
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
					[](const PlayerDecisionView::MonsterLocationDecision& decision) noexcept -> nlohmann::json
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
								{"card", decision.card},
								{"candidates", std::move(columns)}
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
