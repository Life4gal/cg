#include <cg/protocol/read.hpp>

#include <algorithm>

namespace cg::protocol
{
	namespace
	{
		[[nodiscard]] auto read_location(const nlohmann::json& value) noexcept(false) -> flow::CardLocation
		{
			const flow::CardLocation location
			{
					.player = optional_field(value, "player", named<domain::Player>),
					.zone = named<domain::Zone>(value.at("zone")),
					.column = optional_field(value, "column", column_of),
					.index = optional_field(value, "index", number<index_type>),
			};
			require(value.size() == 1uz + location.player.has_value() + location.column.has_value() + location.index.has_value());
			if (location.zone == domain::Zone::HAND || location.zone == domain::Zone::GRAVEYARD)
			{
				require(location.player && !location.column && location.index);
			}
			else
			{
				require(!location.index);
				check_slot(location.zone, location.player, location.column);
			}

			return location;
		}

		[[nodiscard]] auto read_selection(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::SelectionCard
		{
			if (value.at("zone") == "deck")
			{
				require(value.size() == 2);
				return flow::PlayerDecisionView::DeckCard{code_of(value.at("code"))};
			}
			return read_location(value);
		}

		[[nodiscard]] auto read_effect(const nlohmann::json& value) noexcept(false) -> dsl::EffectRef
		{
			require(value.size() == 2);
			return {.code = code_of(value.at("code")), .index = number<dsl::EffectRef::index_type>(value.at("index"))};
		}

		[[nodiscard]] auto read_placement(const nlohmann::json& value) noexcept(false) -> domain::Placement
		{
			const auto position = named<domain::Position>(value.at("position"));
			if (value.at("zone") == "field_spell")
			{
				require(value.size() == 2);
				return domain::FieldSpellPlacement{position};
			}
			require(value.size() == 3 && value.at("zone") == "spell_trap");
			return domain::SpellTrapPlacement{.column = column_of(value.at("column")), .position = position};
		}

		[[nodiscard]] auto read_action(const flow::CatalogAction action, const nlohmann::json& value) noexcept(false) -> flow::PlayerActionView::Candidate
		{
			using enum flow::CatalogAction;
			switch (action)
			{
				case ADVANCE_PHASE:
				{
					require(value.size() == 1);

					const auto& destination = value.at("destination");
					if (destination == "end_turn")
					{
						return flow::PlayerActionView::AdvancePhase{};
					}
					return flow::PlayerActionView::AdvancePhase{named<domain::Phase>(destination)};
				}
				case NORMAL_SUMMON:
				case SET_SUMMON:
				{
					require(value.size() == 3);

					return flow::PlayerActionView::Summon
					{
							.card = read_location(value.at("card")),
							.column = column_of(value.at("column")),
							.tributes = array_of(value.at("tributes"), read_location),
					};
				}
				case FLIP_SUMMON:
				{
					require(value.size() == 1);

					return flow::PlayerActionView::FlipSummon{read_location(value.at("card"))};
				}
				case CHANGE_POSITION:
				{
					require(value.size() == 2);

					return flow::PlayerActionView::ChangePosition{.card = read_location(value.at("card")), .position = named<domain::Position>(value.at("position"))};
				}
				case DECLARE_ATTACK:
				{
					require(value.size() == 2);

					flow::PlayerActionView::DeclareAttack attack{.attacker = read_location(value.at("attacker")), .target = std::nullopt};
					if (const auto& target = value.at("target"); !target.is_null())
					{
						attack.target = read_location(target);
					}

					return attack;
				}
				case ACTIVATE:
				{
					require(value.size() == 2);

					return flow::PlayerActionView::Activate{.card = read_location(value.at("card")), .effect = read_effect(value.at("effect"))};
				}
				case SET_SPELL_TRAP:
				{
					require(value.size() == 2);

					return flow::PlayerActionView::SetSpellTrap{.card = read_location(value.at("card")), .placement = read_placement(value.at("placement"))};
				}
				default: // NOLINT(clang-diagnostic-covered-switch-default)
				{
					throw InvalidMessage{};
				}
			}
		}

		[[nodiscard]] auto read_speed(const nlohmann::json& value) noexcept(false) -> domain::EffectSpeed
		{
			const auto speed = domain::EffectSpeed{number<std::uint8_t>(value)};
			require(magic_enum::enum_contains(speed));

			return speed;
		}

		[[nodiscard]] auto read_trigger(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::TriggerOrderDecision::Choice
		{
			using choice_type = flow::PlayerDecisionView::TriggerOrderDecision::Choice;

			const auto event = std::ranges::find(triggers, value.at("event").get_ref<const nlohmann::json::string_t&>(), &TriggerName::name);
			require(event != triggers.end());
			const choice_type choice
			{
					.source = read_location(value.at("source")),
					.effect = read_effect(value.at("effect")),
					.event = event->source,
					.chain_link = number<choice_type::link_type>(value.at("chain_link")),
					.player = optional_field(value, "player", named<domain::Player>),
					.amount = optional_field(value, "amount", number<choice_type::amount_type>),
			};
			require(value.size() == 4uz + choice.player.has_value() + choice.amount.has_value());

			return choice;
		}

		[[nodiscard]] auto read_response(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::ChainResponseDecision::Choice
		{
			require(value.size() == 3);

			return {
					.source = read_location(value.at("source")),
					.effect = read_effect(value.at("effect")),
					.speed = read_speed(value.at("speed"))
			};
		}

		[[nodiscard]] auto read_replay(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::AttackReplayDecision::Choice
		{
			const auto& kind = value.at("kind").get_ref<const nlohmann::json::string_t&>();
			if (kind == "cancel" && value.size() == 1)
			{
				return execution::CancelAttack{};
			}
			if (kind == "direct" && value.size() == 1)
			{
				return execution::DirectAttack{};
			}
			require(kind == "monster" && value.size() == 2);

			return read_location(value.at("target"));
		}

		[[nodiscard]] auto read_payload(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::Payload
		{
			const auto& kind = value.at("kind").get_ref<const nlohmann::json::string_t&>();
			const auto& candidates = value.at("candidates");

			if (kind == "chain_response")
			{
				require(value.size() == 7);

				return flow::PlayerDecisionView::ChainResponseDecision
				{
						.length = number<flow::PlayerDecisionView::ChainResponseDecision::length_type>(value.at("length")),
						.speed = read_speed(value.at("speed")),
						.has_hint = value.at("has_hint").get<bool>(),
						.candidates = array_of(candidates, read_response),
				};
			}
			if (kind == "card_selection")
			{
				require(value.size() == 6);

				flow::PlayerDecisionView::CardSelectionDecision selection
				{
						.min = number<index_type>(value.at("min")),
						.max = number<index_type>(value.at("max")),
						.candidates = array_of(candidates, read_selection),
				};
				require(selection.min <= selection.max && selection.min <= selection.candidates.size());

				return selection;
			}

			require(value.size() == 5);

			if (kind == "trigger_order")
			{
				return flow::PlayerDecisionView::TriggerOrderDecision
				{
						.optional = value.at("optional").get<bool>(),
						.candidates = array_of(candidates, read_trigger)
				};
			}
			if (kind == "attack_replay")
			{
				return flow::PlayerDecisionView::AttackReplayDecision
				{
						.attacker = read_location(value.at("attacker")),
						.candidates = array_of(candidates, read_replay)
				};
			}

			if (kind == "field_location")
			{
				return flow::PlayerDecisionView::FieldLocationDecision
				{
						.card = read_selection(value.at("card")),
						.candidates = array_of(candidates, read_location)
				};
			}
			if (kind == "monster_position")
			{
				return flow::PlayerDecisionView::MonsterPositionDecision
				{
						.card = read_selection(value.at("card")),
						.candidates = array_of(candidates, named<domain::Position>)
				};
			}

			throw InvalidMessage{};
		}
	}

	auto read_options(const nlohmann::json& value) noexcept(false) -> flow::PlayerActionView
	{
		require(value.size() == 3);

		const auto id = value.at("id").get<flow::CatalogId>();
		return
		{
				.id = id,
				.player = named<domain::Player>(value.at("player")),
				.candidates = array_of(
					value.at("candidates"),
					[id](const nlohmann::json& candidate) noexcept -> flow::PlayerActionView::Candidate
					{
						return read_action(id.action, candidate);
					}
				),
		};
	}

	auto read_decision(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView
	{
		return
		{
				.id = value.at("id").get<flow::DecisionId>(),
				.player = named<domain::Player>(value.at("player")),
				.payload = read_payload(value)
		};
	}
}
