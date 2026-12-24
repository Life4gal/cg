#include <cg/content/card_reader_json.hpp>

#include <format>
#include <ranges>

#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto CardReaderJson::read_activated_effect_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::ActivatedEffect>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "activated");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"type", "activation", "zones", "condition", "cost", "target", "effect", "usage", "mutex", "properties", "hint_timing"}))
		{
			fail(path, "activated effect allows only `type` / `activation` / `zones` / `condition` / `cost` / `target` / `effect` / `usage` / `mutex` / `properties` / `hint_timing`");
			return std::nullopt;
		}

		auto activation_path = std::format("{}.activation", path);

		const auto activation_it = json.find("activation");
		if (activation_it == json.end())
		{
			fail(std::move(activation_path), "missing");
			return std::nullopt;
		}
		auto activation = read_activated_effect_activation(activation_it, activation_path);
		if (!activation.has_value())
		{
			return std::nullopt;
		}

		utility::EnumMask<domain::Zone> activation_zones{};
		if (const auto it = json.find("zones");
			it != json.end())
		{
			auto zones_path = std::format("{}.zones", path);

			if (!it.value().is_array())
			{
				fail(std::move(zones_path), "must be an array");
				return std::nullopt;
			}

			for (const auto [index, item]: it.value() | std::views::enumerate)
			{
				auto item_path = std::format("{}[{}]", zones_path, index);

				if (!item.is_string())
				{
					fail(std::move(item_path), "must be a string");
					return std::nullopt;
				}
				const auto& text = item.get_ref<const nlohmann::json::string_t&>();
				const auto zone = utility::from_string<domain::Zone>(text);
				if (!zone.has_value())
				{
					fail(std::move(item_path), std::format("unknown zone `{}`", text));
					return std::nullopt;
				}

				activation_zones.add_with(*zone);
			}
		}

		std::optional<dsl::Expression> condition;
		if (const auto it = json.find("condition");
			it != json.end())
		{
			const auto condition_path = std::format("{}.condition", path);

			condition = read_expression(it.value(), types_.get().find("bool")->id, condition_path);
			if (!condition.has_value())
			{
				return std::nullopt;
			}
		}

		dsl::StatementList cost;
		dsl::StatementList target;
		dsl::StatementList effect;
		bool error = false;
		const auto do_read = [&](const std::string_view name, dsl::StatementList& out) noexcept -> void
		{
			if (error)
			{
				return;
			}

			if (const auto it = json.find(name);
				it != json.end())
			{
				const auto name_path = std::format("{}.{}", path, name);

				if (auto list = read_statement_list(it.value(), name_path);
					!list.has_value())
				{
					error = true;
				}
				else
				{
					out = *std::move(list);
				}
			}
		};

		// 效果帧作用域(cost/target/effect共享)
		scopes_.emplace_back();
		do_read("cost", cost);
		do_read("target", target);
		do_read("effect", effect);
		scopes_.pop_back();

		if (error)
		{
			return std::nullopt;
		}

		dsl::HintTimingList hints{};
		if (const auto it = json.find("hint_timing");
			it != json.end())
		{
			const auto hint_timing_path = std::format("{}.hint_timing", path);

			auto parsed = read_activated_hint_timing_list(*it, hint_timing_path);
			if (!parsed)
			{
				return std::nullopt;
			}

			hints = *std::move(parsed);
		}

		return dsl::ActivatedEffect
		{
				.activation = *std::move(activation),
				.activation_zones = activation_zones,
				.condition = std::move(condition),
				.cost = std::move(cost),
				.target = std::move(target),
				.effect = std::move(effect),
				.hint_timing = std::move(hints),
		};
	}

	auto CardReaderJson::read_activated_effect_activation(
		const nlohmann::json::const_iterator& activation,
		const std::string_view path
	) noexcept -> std::optional<dsl::ActivationKind>
	{
		if (!activation.value().is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		auto mode_path = std::format("{}.mode", path);

		const auto mode_it = activation.value().find("mode");
		if (mode_it == activation.value().end() || !mode_it.value().is_string())
		{
			fail(std::move(mode_path), "must be a string");
			return std::nullopt;
		}

		const auto& mode = mode_it.value().get_ref<const nlohmann::json::string_t&>();

		utility::EnumMask<domain::Phase> phases{};
		if (mode == "activation" || mode == "quick")
		{
			if (const auto phases_it = activation.value().find("phases");
				phases_it != activation.value().end())
			{
				auto phases_path = std::format("{}.phases", path);

				if (!phases_it.value().is_array() || phases_it.value().empty())
				{
					fail(std::move(phases_path), "expected a non-empty array of phases");
					return std::nullopt;
				}

				for (const auto [index, item]: *phases_it | std::views::enumerate)
				{
					auto item_path = std::format("{}[{}]", phases_path, index);

					if (!item.is_string())
					{
						fail(std::move(item_path), "must be a string");
						return std::nullopt;
					}

					const auto& text = item.get_ref<const nlohmann::json::string_t&>();
					const auto phase = utility::from_string<domain::Phase>(text);
					if (!phase.has_value() || phases.contains(*phase))
					{
						fail(std::move(item_path), "unknown or duplicate phase");
						return std::nullopt;
					}

					phases.add_with(*phase);
				}
			}
		}

		if (mode == "activation")
		{
			if (!json::only_specified_keys(activation.value(), {"mode", "source", "condition", "timing", "phases"}))
			{
				fail(path, "activation allows only `mode` / `source` / `condition` / `timing` / `phases`");
				return std::nullopt;
			}

			dsl::CardActivation card{.timing = std::nullopt, .phases = phases};
			if (const auto it = activation.value().find("source");
				it != activation.value().end())
			{
				auto spec = read_activated_effect_activation_trigger_spec(activation.value(), path);
				if (!spec.has_value())
				{
					return std::nullopt;
				}

				card.timing = std::move(spec);
				return dsl::ActivationKind{std::move(card)};
			}

			if (activation.value().contains("condition") || activation.value().contains("timing"))
			{
				fail(path, "`condition` / `timing` require `source`");
				return std::nullopt;
			}

			return dsl::ActivationKind{std::move(card)};
		}

		if (mode == "ignition")
		{
			if (!json::only_specified_keys(activation.value(), {"mode"}))
			{
				fail(path, "ignition allows only `mode`");
				return std::nullopt;
			}

			return dsl::ActivationKind{dsl::Ignition{}};
		}

		if (mode == "trigger")
		{
			if (!json::only_specified_keys(activation.value(), {"mode", "source", "condition", "timing", "optional"}))
			{
				fail(path, "trigger allows only `mode` / `source` / `condition` / `timing` / `optional`");
				return std::nullopt;
			}

			auto spec = read_activated_effect_activation_trigger_spec(activation.value(), path);
			if (!spec.has_value())
			{
				return std::nullopt;
			}

			auto optional = false;
			if (const auto it = activation.value().find("optional");
				it != activation.value().end())
			{
				auto optional_path = std::format("{}.optional", path);

				if (!it.value().is_boolean())
				{
					fail(std::move(optional_path), "must be a boolean");
					return std::nullopt;
				}
				const auto b = it.value().get<nlohmann::json::boolean_t>();

				optional = b;
			}

			return dsl::ActivationKind
			{
					dsl::Trigger
					{
							.spec = *std::move(spec),
							.optional = optional,
					}
			};
		}

		if (mode == "quick")
		{
			if (!json::only_specified_keys(activation.value(), {"mode", "phases", "turn_player"}))
			{
				fail(path, "quick allows only `mode` / `phases` / `turn_player`");
				return std::nullopt;
			}

			dsl::Quick quick{.phases = phases, .turn_player = std::nullopt};
			if (const auto it = activation.value().find("turn_player"); it != activation.value().end())
			{
				auto turn_player_path = std::format("{}.turn_player", path);

				if (!it.value().is_string())
				{
					fail(std::move(turn_player_path), "must be a string");
					return std::nullopt;
				}

				const auto& text = it.value().get_ref<const nlohmann::json::string_t&>();
				const auto turn_player = utility::from_string<domain::RelativePlayer>(text);
				if (!turn_player.has_value())
				{
					fail(std::move(turn_player_path), "expected SELF or OPPONENT");
					return std::nullopt;
				}

				quick.turn_player = turn_player;
			}

			return dsl::ActivationKind{quick};
		}

		fail(std::move(mode_path), std::format("unknown activation mode `{}`", mode));
		return std::nullopt;
	}

	auto CardReaderJson::read_activated_effect_activation_trigger_source_list(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::TriggerSourceList>
	{
		// [{"event":…}, {"phase":…}]
		if (json.is_array())
		{
			if (json.empty())
			{
				fail(path, "trigger source list must not be empty");
				return std::nullopt;
			}

			dsl::TriggerSourceList sources{};
			sources.reserve(json.size());

			for (const auto [index, item]: json | std::views::enumerate)
			{
				const auto item_path = std::format("{}[{}]", path, index);

				const auto source = read_activated_effect_activation_trigger_source(item, item_path);
				if (!source.has_value())
				{
					return std::nullopt;
				}

				sources.push_back(*source);
			}

			return sources;
		}

		// {"event":…}
		if (json.is_object())
		{
			const auto source = read_activated_effect_activation_trigger_source(json, path);
			if (!source.has_value())
			{
				return std::nullopt;
			}

			dsl::TriggerSourceList list{};
			list.reserve(1);
			list.push_back(*source);

			return list;
		}

		fail(path, "unknown trigger list type");
		return std::nullopt;
	}

	auto CardReaderJson::read_activated_effect_activation_trigger_source(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::TriggerSource>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());

		if (!json.is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(json, {"event", "phase", "battle_step", "damage_step"}))
		{
			fail(path, "allows only `event` / `phase` / `battle_step` / `damage_step`");
			return std::nullopt;
		}

		const auto do_parse = [&]<typename EnumType, typename Result>(const std::string_view name, const nlohmann::json::const_iterator& it) noexcept -> std::optional<dsl::TriggerSource>
		{
			auto name_path = std::format("{}.{}", path, name);

			if (!it.value().is_string())
			{
				fail(std::move(name_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = it.value().get_ref<const nlohmann::json::string_t&>();
			const auto e = utility::from_string<EnumType>(text);
			if (!e.has_value())
			{
				fail(std::move(name_path), std::format("unknown {} `{}`", name, text));
				return std::nullopt;
			}

			return dsl::TriggerSource{Result{*e}};
		};

		if (const auto it = json.find("event");
			it != json.end())
		{
			return do_parse.operator()<domain::EventCode, domain::EventCode>("event", it);
		}

		if (const auto it = json.find("phase");
			it != json.end())
		{
			return do_parse.operator()<domain::Phase, dsl::PeriodRef>("phase", it);
		}

		if (const auto it = json.find("battle_step");
			it != json.end())
		{
			return do_parse.operator()<domain::BattleStep, dsl::PeriodRef>("battle_step", it);
		}

		if (const auto it = json.find("damage_step");
			it != json.end())
		{
			return do_parse.operator()<domain::DamageStep, dsl::PeriodRef>("damage_step", it);
		}

		fail(path, "trigger source requires one of `event` / `phase` / `battle_step` / `damage_step`");
		return std::nullopt;
	}

	auto CardReaderJson::read_activated_effect_activation_trigger_spec(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::TriggerSpec>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		auto source_path = std::format("{}.source", path);

		const auto source_it = json.find("source");
		if (source_it == json.end())
		{
			fail(std::move(source_path), "missing");
			return std::nullopt;
		}
		auto sources = read_activated_effect_activation_trigger_source_list(source_it.value(), source_path);
		if (!sources.has_value())
		{
			return std::nullopt;
		}

		std::optional<dsl::Expression> condition;
		if (const auto it = json.find("condition");
			it != json.end())
		{
			const auto condition_path = std::format("{}.condition", path);

			condition = read_expression(it.value(), types_.get().find("bool")->id, condition_path);
			if (!condition.has_value())
			{
				return std::nullopt;
			}
		}

		auto timing = dsl::TriggerTiming::WHEN;
		if (const auto it = json.find("timing");
			it != json.end())
		{
			auto timing_path = std::format("{}.timing", path);

			if (!it.value().is_string())
			{
				fail(std::move(timing_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = it.value().get_ref<const nlohmann::json::string_t&>();
			const auto e = utility::from_string<dsl::TriggerTiming>(text);
			if (!e.has_value())
			{
				fail(std::move(timing_path), std::format("unknown trigger timing `{}`", text));
				return std::nullopt;
			}

			timing = *e;
		}

		return dsl::TriggerSpec
		{
				.sources = *std::move(sources),
				.condition = std::move(condition),
				.timing = timing,
		};
	}

	auto CardReaderJson::read_activated_hint_timing_list(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::HintTimingList>
	{
		if (!json.is_array() || json.empty())
		{
			fail(path, "expected a non-empty array of hint timings");
			return std::nullopt;
		}

		dsl::HintTimingList hints{};
		hints.reserve(json.size());

		for (const auto [index, item]: json | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", path, index);

			const auto side_it = item.find("side");
			if (!item.is_object() || item.size() != (side_it != item.end() ? 2u : 1u))
			{
				fail(item_path, "expected one hint source and optional `side`");
				return std::nullopt;
			}

			auto source_json = item;
			source_json.erase("side");
			const auto source = read_activated_effect_activation_trigger_source(source_json, item_path);
			if (!source)
			{
				return std::nullopt;
			}

			dsl::HintTiming hint{.source = *source, .sides = {domain::RelativePlayer::SELF, domain::RelativePlayer::OPPONENT}};
			if (side_it != item.end())
			{
				auto side_path = std::format("{}.side", item_path);

				if (!side_it.value().is_string())
				{
					fail(std::move(side_path), "must be a string");
					return std::nullopt;
				}

				const auto& text = side_it.value().get_ref<const nlohmann::json::string_t&>();
				if (text != "BOTH")
				{
					const auto player = utility::from_string<domain::RelativePlayer>(text);

					if (!player.has_value())
					{
						fail(std::move(side_path), "expected SELF, OPPONENT or BOTH");
						return std::nullopt;
					}

					hint.sides = {*player};
				}
			}

			hints.push_back(hint);
		}

		return hints;
	}
}
