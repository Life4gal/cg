#include <cg/protocol/read.hpp>

#include <algorithm>

namespace cg::protocol
{
	namespace
	{
		[[nodiscard]] auto read_requirements(const nlohmann::json& value) noexcept(false) -> execution::NormalSummonRequirementList
		{
			using requirement_type = execution::NormalSummonRequirement;
			using source_type = domain::SummonMaterialSource;

			require(value.is_array());

			execution::NormalSummonRequirementList entries;
			for (const auto& entry: value)
			{
				const auto count = number<requirement_type::size_type>(entry.at("tributes"));
				require(entry.size() == 2 && !std::ranges::contains(entries, count, &requirement_type::tributes));

				const auto& sources = entry.at("sources");
				require(sources.is_array() && !sources.empty());

				requirement_type requirement{.tributes = count, .sources = {}};
				for (const auto& source: sources)
				{
					require(source == "field" || source == "opponent_field");
					const auto kind = source == "field" ? source_type::FIELD : source_type::OPPONENT_FIELD;
					require(!requirement.sources.contains(kind));
					requirement.sources.add_with(kind);
				}

				entries.push_back(requirement);
			}

			return entries;
		}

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
			if (
				location.zone == domain::Zone::HAND ||
				location.zone == domain::Zone::GRAVEYARD ||
				location.zone == domain::Zone::EXTRA_DECK
			)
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

		[[nodiscard]] auto read_locations(const nlohmann::json& values) noexcept(false) -> flow::CardLocations
		{
			require(values.is_array());

			flow::CardLocations result;
			result.reserve(values.size());
			for (const auto& value: values)
			{
				result.push_back(read_location(value));
			}

			return result;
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

		[[nodiscard]] auto read_route(const nlohmann::json& value) noexcept(false) -> dsl::SpecialSummonRoute
		{
			require(value.size() == 3);

			const auto code = code_of(value.at("code"));
			if (value.at("kind") == "rule")
			{
				return dsl::SummonProcedureRef{.code = code, .index = number<dsl::SummonProcedureRef::index_type>(value.at("index"))};
			}

			require(value.at("kind") == "effect");
			return dsl::EffectRef
			{
					.code = code,
					.index = number<dsl::EffectRef::index_type>(value.at("index"))
			};
		}

		[[nodiscard]] auto read_synchro(const nlohmann::json& input) noexcept(false) -> execution::SynchroRequirement
		{
			require(input.size() == 3uz + input.contains("max"));
			require(input.at("candidates").size() <= domain::total_field_columns + domain::total_extra_columns);

			return execution::SynchroRequirement
			{
					.level = number<execution::SynchroCandidate::level_type>(input.at("level")),
					.min_non_tuners = number<execution::SynchroRequirement::size_type>(input.at("min")),
					.max_non_tuners = optional_field(input, "max", number<execution::SynchroRequirement::size_type>),
					.candidates = array_of(
						input.at("candidates"),
						[](const nlohmann::json& item) noexcept(false) -> execution::SynchroCandidate
						{
							require(item.size() == 4);

							const auto column = column_of(item.at("column"));
							const auto extra = item.at("zone") == "extra_monster";
							require(extra ? std::ranges::contains(domain::extra_columns, column) : item.at("zone") == "monster");

							return {
									.location = extra
										            ? domain::AnyMonsterLocation{domain::ExtraMonsterLocation{column}}
										            : domain::AnyMonsterLocation{domain::MonsterLocation{column}},
									.level = number<execution::SynchroCandidate::level_type>(item.at("level")),
									.tuner = item.at("tuner").get<bool>(),
							};
						}
					),
			};
		}

		[[nodiscard]] auto read_material_slots(const nlohmann::json& input) noexcept(false) -> std::vector<domain::AnyMonsterLocation>
		{
			require(input.at("candidates").size() <= domain::total_field_columns + domain::total_extra_columns);

			return array_of(
				input.at("candidates"),
				[](const nlohmann::json& item) noexcept(false) -> domain::AnyMonsterLocation
				{
					require(item.size() == 2);

					const auto column = column_of(item.at("column"));
					if (item.at("zone") == "extra_monster")
					{
						require(std::ranges::contains(domain::extra_columns, column));
						return domain::ExtraMonsterLocation{column};
					}

					require(item.at("zone") == "monster");
					return domain::MonsterLocation{column};
				}
			);
		}

		[[nodiscard]] auto read_xyz(const nlohmann::json& input) noexcept(false) -> execution::XyzRequirement
		{
			require(input.size() == 3);

			return
			{
					.overlay = input.at("overlay").get<bool>(),
					.count = number<execution::XyzRequirement::size_type>(input.at("count")),
					.candidates = read_material_slots(input)
			};
		}

		[[nodiscard]] auto read_link(const nlohmann::json& input) noexcept(false) -> execution::LinkRequirement
		{
			require(input.size() == 4);

			return
			{
					.target = read_markers(input.at("target")),
					.min_materials = number<execution::LinkRequirement::size_type>(input.at("min")),
					.max_materials = number<execution::LinkRequirement::size_type>(input.at("max")),
					.candidates = read_material_slots(input)
			};
		}

		[[nodiscard]] auto read_special_requirement(const nlohmann::json& value) noexcept(false) -> flow::SpecialSummonRouteView
		{
			require(value.size() == 3uz + (value.contains("selection") || value.contains("synchro") || value.contains("xyz") || value.contains("link")));

			flow::SpecialSummonRouteView result
			{
					.card = read_location(value.at("card")),
					.route = read_route(value.at("route")),
					.allow_defense = value.at("allow_defense").get<bool>(),
					.requirement = flow::SpecialSummonRouteView::NoSelection{},
			};
			if (value.contains("selection"))
			{
				const auto& input = value.at("selection");
				require(input.size() == 3);

				result.requirement = flow::SpecialSummonRouteView::HandSelection
				{
						.min = number<std::size_t>(input.at("min")),
						.max = number<std::size_t>(input.at("max")),
						.candidates = read_locations(input.at("candidates")),
				};
			}
			else if (value.contains("synchro"))
			{
				result.requirement = read_synchro(value.at("synchro"));
			}
			else if (value.contains("xyz"))
			{
				result.requirement = read_xyz(value.at("xyz"));
			}
			else if (value.contains("link"))
			{
				result.requirement = read_link(value.at("link"));
			}

			return result;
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

		[[nodiscard]] auto read_replay(const nlohmann::json& value) noexcept(false) -> flow::PlayerDecisionView::AttackReplayDecision::choice_type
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

		[[nodiscard]] auto read_payload(const nlohmann::json& value, const flow::PlayerView& view) noexcept(false) -> flow::PlayerDecisionView::Payload
		{
			const auto& kind = value.at("kind").get_ref<const nlohmann::json::string_t&>();

			if (kind == "overlay_selection")
			{
				require(value.size() == 4);

				return flow::PlayerDecisionView::OverlaySelectionDecision
				{
						.host = read_location(value.at("host"))
				};
			}
			if (kind == "synchro_material")
			{
				require(value.size() == 9);

				const auto columns = [](const nlohmann::json& list, const bool extra) noexcept(false) -> utility::EnumMask<domain::FieldColumn>
				{
					utility::EnumMask<domain::FieldColumn> result{};
					for (const auto column: array_of(list, column_of))
					{
						require(!result.contains(column) && (!extra || std::ranges::contains(domain::extra_columns, column)));
						result.add_with(column);
					}

					return result;
				};
				execution::SynchroSelection selection
				{
						.requirement = read_synchro(value.at("synchro")),
						.field =
						{
								.main = columns(value.at("main"), false),
								.own_extra = columns(value.at("own_extra"), true),
								.other_extra = columns(value.at("other_extra"), true),
						},
						.required = number<std::size_t>(value.at("required")),
				};
				const auto card = read_location(value.at("card"));

				return flow::PlayerDecisionView::SynchroMaterialDecision
				{
						.card = card,
						.selection = std::move(selection)
				};
			}
			if (kind == "xyz_procedure")
			{
				require(value.size() == 5);

				return flow::PlayerDecisionView::XyzProcedureDecision
				{
						.card = read_location(value.at("card")),
						.candidates = array_of(value.at("candidates"), read_xyz)
				};
			}
			if (kind == "xyz_material")
			{
				require(value.size() == 5);

				return flow::PlayerDecisionView::XyzMaterialDecision
				{
						.card = read_location(value.at("card")),
						.selection = {.requirement = read_xyz(value.at("xyz"))}
				};
			}
			if (kind == "link_material")
			{
				require(value.size() == 6);

				return flow::PlayerDecisionView::LinkMaterialDecision
				{
						.card = read_location(value.at("card")),
						.selection =
						{
								.requirement = read_link(value.at("link")),
								.field = view.make_link_field(),
								.required = number<std::size_t>(value.at("required"))
						}
				};
			}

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

			require(value.size() == 5uz);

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

	auto read_actions(const nlohmann::json& value, const session_type session, const flow::PlayerView& view) noexcept(false) -> flow::ActionContext
	{
		require(value.size() == 7);

		const auto monster = [](const nlohmann::json& entry) noexcept(false) -> flow::ActionContext::Monster
		{
			require(entry.size() == 6);

			return {
					.card = read_location(entry.at("card")),
					.summoned = entry.at("summoned").get<bool>(),
					.position_changed = entry.at("position_changed").get<bool>(),
					.attacked = entry.at("attacked").get<bool>(),
					.cannot_attack = entry.at("cannot_attack").get<bool>(),
					.direct_attack = entry.at("direct_attack").get<bool>(),
			};
		};
		const auto activation = [](const nlohmann::json& entry) noexcept(false) -> flow::action::Activate
		{
			require(entry.size() == 2);

			return
			{
					.card = read_location(entry.at("card")),
					.effect = read_effect(entry.at("effect"))
			};
		};
		const auto set_zone = [](const nlohmann::json& entry) noexcept(false) -> std::optional<domain::Zone>
		{
			if (entry.is_null())
			{
				return std::nullopt;
			}

			const auto zone = named<domain::Zone>(entry);
			require(domain::backrow_zones.contains(zone));
			return zone;
		};

		flow::ActionContext context
		{
				.id = {.session = session, .revision = identifier(value.at("revision"))},
				.monsters = array_of(value.at("monsters"), monster),
				.activations = array_of(value.at("activations"), activation),
				.set_zones = array_of(value.at("set_zones"), set_zone),
				.normal_summon_remaining = value.at("normal_summon_remaining").get<bool>(),
				.normal_summons = array_of(value.at("normal_summons"), read_requirements),
				.special_summons = [](std::vector<flow::SpecialSummonRouteView> list) noexcept -> flow::SpecialSummonRouteViewList
				{
					return {std::make_move_iterator(list.begin()), std::make_move_iterator(list.end())};
				}(array_of(value.at("special_summons"), read_special_requirement)),
		};
		require(context.valid_for(view));

		return context;
	}

	auto read_special_summon(const nlohmann::json& value) noexcept(false) -> flow::action::SpecialSummon
	{
		const auto& placement = value.at("placement");
		require(value.size() == 6 && value.at("player") == "self" && placement.size() == 3);

		const auto column = column_of(placement.at("column"));
		const auto position = named<domain::Position>(placement.at("position"));
		const auto extra = placement.at("zone") == "extra_monster";
		require(extra || placement.at("zone") == "monster");

		flow::action::SpecialSummon summon
		{
				.card = read_location(value.at("card")),
				.route = read_route(value.at("route")),
				.parameters = {},
				.player = domain::RelativePlayer::SELF,
				.placement = extra
					             ? domain::AnyMonsterPlacement{domain::ExtraMonsterPlacement{.column = column, .position = position}}
					             : domain::AnyMonsterPlacement{domain::MonsterPlacement{.column = column, .position = position}},
		};

		if (value.contains("synchro"))
		{
			const auto& selected = value.at("synchro");
			require(selected.size() == 2 && selected.at("non_tuners").size() < domain::total_field_columns + domain::total_extra_columns);

			summon.parameters = flow::action::SpecialSummon::synchro_materials_type
			{
					.tuner = read_location(selected.at("tuner")),
					.non_tuners = read_locations(selected.at("non_tuners"))
			};
		}
		else if (value.contains("xyz"))
		{
			require(value.at("xyz").size() <= domain::total_field_columns + domain::total_extra_columns);

			summon.parameters = flow::action::SpecialSummon::xyz_materials_type
			{
					.cards = read_locations(value.at("xyz"))
			};
		}
		else if (value.contains("link"))
		{
			require(value.at("link").size() <= domain::total_field_columns + domain::total_extra_columns);

			summon.parameters = flow::action::SpecialSummon::link_materials_type
			{
					.cards = read_locations(value.at("link"))
			};
		}
		else
		{
			require(value.at("inputs").size() <= 1);

			summon.parameters = flow::action::SpecialSummon::inputs_type
			{
					.groups = array_of(value.at("inputs"), read_locations)
			};
		}
		require(summon.valid_locations());

		return summon;
	}

	auto read_summon(const nlohmann::json& value, const domain::NormalSummonType type) noexcept(false) -> flow::action::NormalSummon
	{
		require(value.size() == 4 && value.at("tributes").size() <= execution::NormalSummonTribute::max_count);

		flow::action::NormalSummon summon
		{
				.card = read_location(value.at("card")),
				.column = column_of(value.at("column")),
				.tributes = read_locations(value.at("tributes")),
				.type = type,
		};
		require(summon.valid_locations());

		return summon;
	}

	auto read_action(const nlohmann::json& value) noexcept(false) -> flow::PlayerAction
	{
		const auto& kind = value.at("kind");
		if (kind == "special_summon")
		{
			return read_special_summon(value);
		}
		if (kind == "advance_phase")
		{
			require(value.size() == 2);

			const auto& destination = value.at("destination");
			if (destination == "end_turn")
			{
				return flow::action::AdvancePhase{};
			}
			return flow::action::AdvancePhase{named<domain::Phase>(destination)};
		}
		if (kind == "normal_summon" || kind == "set_summon")
		{
			return read_summon(value, kind == "set_summon" ? domain::NormalSummonType::SET : domain::NormalSummonType::SUMMON);
		}
		if (kind == "flip_summon")
		{
			require(value.size() == 2);

			return flow::action::FlipSummon{read_location(value.at("card"))};
		}
		if (kind == "change_position")
		{
			require(value.size() == 3);

			return flow::action::ChangePosition
			{
					.card = read_location(value.at("card")),
					.position = named<domain::Position>(value.at("position"))
			};
		}
		if (kind == "declare_attack")
		{
			require(value.size() == 3);

			flow::action::DeclareAttack attack{.attacker = read_location(value.at("attacker")), .target = std::nullopt};
			if (const auto& target = value.at("target"); !target.is_null())
			{
				attack.target = read_location(target);
			}

			return attack;
		}
		if (kind == "activate")
		{
			require(value.size() == 3);

			return flow::action::Activate
			{
					.card = read_location(value.at("card")),
					.effect = read_effect(value.at("effect"))
			};
		}
		if (kind == "set_spell_trap")
		{
			require(value.size() == 3);

			return flow::action::SetSpellTrap
			{
					.card = read_location(value.at("card")),
					.placement = read_placement(value.at("placement"))
			};
		}

		throw InvalidMessage{};
	}

	auto read_decision(const nlohmann::json& value, const flow::PlayerView& view) noexcept(false) -> flow::PlayerDecisionView
	{
		return
		{
				.id = value.at("id").get<flow::DecisionId>(),
				.player = named<domain::Player>(value.at("player")),
				.payload = read_payload(value, view)
		};
	}
}
