#include <cg/content/card_reader_json.hpp>

#include <format>
#include <limits>
#include <ranges>

#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto CardReaderJson::read_effect_list(
		const nlohmann::json::const_iterator& effects,
		const std::string_view path
	) noexcept -> std::optional<dsl::EffectList>
	{
		if (!effects.value().is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		if (effects.value().size() > dsl::EffectRef::max_count)
		{
			fail(path, std::format("too many effects ({} > {})", effects.value().size(), dsl::EffectRef::max_count));
			return std::nullopt;
		}

		dsl::EffectList list{};
		list.reserve(effects.value().size());

		for (const auto [index, item]: effects.value() | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", path, index);

			auto body = read_effect_body(item, item_path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			// usage/properties/mutex属于EffectBody,但是不在EffectBody中解析

			std::optional<dsl::UsageRestriction> usage;
			if (const auto it = item.find("usage");
				it != item.end())
			{
				auto usage_path = std::format("{}.usage", item_path);

				if (!it.value().is_object())
				{
					fail(std::move(usage_path), "must be an object");
					return std::nullopt;
				}

				const auto parsed = read_effect_usage_restriction(it, usage_path);
				if (!parsed.has_value())
				{
					return std::nullopt;
				}

				usage = *parsed;
			}

			std::optional<std::size_t> mutex_index;
			if (const auto it = item.find("mutex");
				it != item.end())
			{
				auto mutex_path = std::format("{}.mutex", item_path);

				if (!it.value().is_number_unsigned())
				{
					fail(std::move(mutex_path), "must be a unsigned integer");
					return std::nullopt;
				}

				const auto v = it.value().get<nlohmann::json::number_unsigned_t>();
				if (v >= dsl::EffectRef::max_count)
				{
					fail(std::move(mutex_path), std::format("mutex target {} out of range", v));
					return std::nullopt;
				}

				if (std::cmp_greater_equal(v, index))
				{
					fail(std::format("{}.effects", path), std::format("mutex target {} must be an earlier effect", v));
					return std::nullopt;
				}

				mutex_index = static_cast<std::size_t>(v);
			}

			utility::EnumMask<dsl::EffectProperty> properties{};
			if (const auto it = item.find("properties");
				it != item.end())
			{
				auto properties_path = std::format("{}.properties", item_path);

				auto parsed = read_effect_properties(it.value(), properties_path);
				if (!parsed.has_value())
				{
					return std::nullopt;
				}

				properties = *parsed;
			}

			if (mutex_index.has_value())
			{
				auto& target_effect = list[*mutex_index];

				// 目标已有组则沿用,否则目标自身
				if (!target_effect.mutex_indices.has_value())
				{
					target_effect.mutex_indices = target_effect.index;
				}

				const auto mutex = *target_effect.mutex_indices;
				list.emplace_back(static_cast<dsl::EffectRef::index_type>(index), *std::move(body), usage, mutex, properties);
			}
			else
			{
				list.emplace_back(static_cast<dsl::EffectRef::index_type>(index), *std::move(body), usage, std::nullopt, properties);
			}
		}

		return list;
	}

	auto CardReaderJson::read_effect_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::EffectBody>
	{
		if (!json.is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		auto type_path = std::format("{}.type", path);

		const auto type_it = json.find("type");
		if (type_it == json.end() || !type_it.value().is_string())
		{
			fail(std::move(type_path), "missing or not a string");
			return std::nullopt;
		}
		const auto& type = type_it.value().get_ref<const nlohmann::json::string_t&>();

		if (type == "activated")
		{
			auto body = read_activated_effect_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::EffectBody{*std::move(body)};
		}

		if (type == "static")
		{
			auto body = read_static_effect_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::EffectBody{*std::move(body)};
		}

		if (type == "unclassified_special_summon")
		{
			auto body = read_unclassified_special_summon_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::EffectBody{*std::move(body)};
		}

		if (type == "normal_summon_permission")
		{
			auto body = read_normal_summon_permission_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::EffectBody{*std::move(body)};
		}

		fail(std::move(type_path), std::format("unknown effect type `{}`", type));
		return std::nullopt;
	}

	auto CardReaderJson::read_static_effect_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::StaticEffect>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "static");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool") && types_.get().contains("card"));

		if (!json::only_specified_keys(json, {"type", "zones", "apply_to", "condition", "modifiers", "usage", "mutex", "properties"}))
		{
			fail(path, "static effect allows only `type` / `zones` / `apply_to` / `condition` / `modifiers` / `usage` / `mutex` / `properties`");
			return std::nullopt;
		}

		auto zones = dsl::StaticEffect::default_zones;
		if (const auto it = json.find("zones");
			it != json.end())
		{
			auto zones_path = std::format("{}.zones", path);

			if (!it.value().is_array())
			{
				fail(std::move(zones_path), "must be an array");
				return std::nullopt;
			}

			zones = {};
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

				zones.add_with(*zone);
			}
		}

		auto apply_to_path = std::format("{}.apply_to", path);

		const auto apply_to_it = json.find("apply_to");
		if (apply_to_it == json.end())
		{
			fail(std::move(apply_to_path), "missing");
			return std::nullopt;
		}

		auto apply_to = read_expression(apply_to_it.value(), types_.get().find("bool")->id, apply_to_path);

		if (!apply_to.has_value())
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

		dsl::StaticModifierList modifiers;
		if (const auto it = json.find("modifiers");
			it != json.end())
		{
			auto modifiers_path = std::format("{}.modifiers", path);

			if (!it.value().is_array())
			{
				fail(std::move(modifiers_path), "must be an array");
				return std::nullopt;
			}

			modifiers.reserve(it.value().size());

			for (const auto [index, item]: it.value() | std::views::enumerate)
			{
				const auto item_path = std::format("{}[{}]", modifiers_path, index);

				auto modifier = read_static_effect_modifier(item, item_path);
				if (!modifier.has_value())
				{
					return std::nullopt;
				}

				modifiers.push_back(*std::move(modifier));
			}
		}

		return dsl::StaticEffect
		{
				.zones = zones,
				.apply_to = {.element = types_.get().find("card")->id, .expression = *std::move(apply_to)},
				.condition = std::move(condition),
				.modifiers = std::move(modifiers),
		};
	}

	auto CardReaderJson::read_static_effect_modifier(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::StaticModifier>
	{
		if (!json.is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(json, {"call", "args"}))
		{
			fail(path, "allows only `call` / `args`");
			return std::nullopt;
		}

		auto call_path = std::format("{}.call", path);

		const auto call_it = json.find("call");
		if (call_it == json.end() || !call_it.value().is_string())
		{
			fail(std::move(call_path), "missing or not a string");
			return std::nullopt;
		}

		const auto& call = call_it.value().get_ref<const nlohmann::json::string_t&>();
		const auto* def = vocabulary_.get().find(call);
		if (def == nullptr)
		{
			fail(std::move(call_path), std::format("unknown primitive `{}`", call));
			return std::nullopt;
		}

		auto args = read_call_arguments(*def, json, path);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		return dsl::StaticModifier{.primitive = def->primitive, .args = *std::move(args)};
	}

	auto CardReaderJson::read_unclassified_special_summon_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::UnclassifiedSpecialSummon>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "unclassified_special_summon");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"type", "condition", "cost", "source_zones", "usage", "mutex", "properties"}))
		{
			fail(path, "unclassified_special_summon allows only `type` / `condition` / `cost` / `source_zones` / `usage` / `mutex` / `properties`");
			return std::nullopt;
		}

		std::optional<dsl::Expression> condition;
		dsl::StatementList cost;
		bool error = false;

		scopes_.emplace_back();
		if (const auto it = json.find("condition");
			it != json.end())
		{
			const auto condition_path = std::format("{}.condition", path);

			condition = read_expression(it.value(), types_.get().find("bool")->id, condition_path);
			if (!condition.has_value())
			{
				error = true;
			}
		}
		if (!error)
		{
			if (const auto it = json.find("cost");
				it != json.end())
			{
				const auto cost_path = std::format("{}.cost", path);

				if (auto c = read_statement_list(it.value(), cost_path);
					!c.has_value())
				{
					error = true;
				}
				else
				{
					cost = *std::move(c);
				}
			}
		}
		scopes_.pop_back();

		if (error)
		{
			return std::nullopt;
		}

		auto source_zones_path = std::format("{}.source_zones", path);

		utility::EnumMask<domain::Zone> source_zones{};
		const auto source_zones_it = json.find("source_zones");
		if (source_zones_it == json.end())
		{
			fail(std::move(source_zones_path), "missing");
			return std::nullopt;
		}

		if (!source_zones_it.value().is_array())
		{
			fail(std::move(source_zones_path), "must be an array");
			return std::nullopt;
		}

		for (const auto [index, item]: source_zones_it.value() | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", source_zones_path, index);

			if (!item.is_string())
			{
				fail(item_path, "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto zone = utility::from_string<domain::Zone>(text);
			if (!zone.has_value())
			{
				fail(item_path, std::format("unknown zone `{}`", text));
				return std::nullopt;
			}

			source_zones.add_with(*zone);
		}

		return dsl::UnclassifiedSpecialSummon
		{
				.condition = std::move(condition),
				.cost = std::move(cost),
				.source_zones = source_zones,
		};
	}

	auto CardReaderJson::read_normal_summon_permission_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::NormalSummonPermission>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "normal_summon_permission");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"type", "condition", "tributes", "sources", "usage", "mutex", "properties"}))
		{
			fail(path, "normal summon permission allows only `type` / `condition` / `tributes` / `sources` / `usage` / `mutex` / `properties`");
			return std::nullopt;
		}

		std::optional<dsl::Expression> condition;
		bool error = false;

		scopes_.emplace_back();
		if (const auto it = json.find("condition");
			it != json.end())
		{
			auto condition_path = std::format("{}.condition", path);

			condition = read_expression(it.value(), types_.get().find("bool")->id, condition_path);
			if (!condition.has_value())
			{
				error = true;
			}
		}
		scopes_.pop_back();

		if (error)
		{
			return std::nullopt;
		}

		std::optional<std::uint8_t> tributes;
		if (const auto it = json.find("tributes");
			it != json.end())
		{
			auto tributes_path = std::format("{}.tributes", path);

			if (!it.value().is_number_unsigned())
			{
				fail(std::move(tributes_path), "must be a non-negative integer");
				return std::nullopt;
			}

			tributes = static_cast<std::uint8_t>(it.value().get<std::uint32_t>());
		}

		utility::EnumMask<domain::SummonMaterialSource> sources{};
		if (const auto it = json.find("sources");
			it != json.end())
		{
			auto sources_path = std::format("{}.sources", path);

			if (!it.value().is_array())
			{
				fail(std::move(sources_path), "must be an array");
				return std::nullopt;
			}

			for (const auto [index, item]: it.value() | std::views::enumerate)
			{
				auto item_path = std::format("{}[{}]", sources_path, index);

				if (!item.is_string())
				{
					fail(std::move(item_path), "must be a string");
					return std::nullopt;
				}

				const auto& text = item.get_ref<const nlohmann::json::string_t&>();
				const auto source = utility::from_string<domain::SummonMaterialSource>(text);
				if (!source.has_value())
				{
					fail(std::move(item_path), std::format("unknown material source `{}`", text));
					return std::nullopt;
				}

				sources.add_with(*source);
			}
		}

		return dsl::NormalSummonPermission
		{
				.condition = std::move(condition),
				.tributes = tributes,
				.sources = sources,
		};
	}

	auto CardReaderJson::read_effect_usage_restriction(
		const nlohmann::json::const_iterator& usage,
		const std::string_view path
	) noexcept -> std::optional<dsl::UsageRestriction>
	{
		if (!usage.value().is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(usage.value(), {"kind", "count", "verb"}))
		{
			fail(path, "allows only `kind` / `count` / `verb`");
			return std::nullopt;
		}

		auto kind_path = std::format("{}.kind", path);

		const auto kind_it = usage.value().find("kind");
		if (kind_it == usage.value().end())
		{
			fail(std::move(kind_path), "missing");
			return std::nullopt;
		}

		utility::EnumMask<dsl::UsageKind> kinds{};
		if (kind_it.value().is_string())
		{
			const auto& kind_text = kind_it.value().get_ref<const nlohmann::json::string_t&>();
			const auto kind = utility::from_string<dsl::UsageKind>(kind_text);
			if (!kind.has_value())
			{
				fail(std::move(kind_path), std::format("unknown kind `{}`", kind_text));
				return std::nullopt;
			}

			kinds.add_with(*kind);
		}
		else if (kind_it.value().is_array())
		{
			for (const auto [index, element]: kind_it.value() | std::views::enumerate)
			{
				auto element_path = std::format("{}[{}]", kind_path, index);
				if (!element.is_string())
				{
					fail(std::move(element_path), "must be a string");
					return std::nullopt;
				}

				const auto& kind_text = element.get_ref<const nlohmann::json::string_t&>();
				const auto kind = utility::from_string<dsl::UsageKind>(kind_text);
				if (!kind.has_value())
				{
					fail(std::move(element_path), std::format("unknown kind `{}`", kind_text));
					return std::nullopt;
				}

				kinds.add_with(*kind);
			}

			if (kinds.empty())
			{
				fail(std::move(kind_path), "must not be empty");
				return std::nullopt;
			}
		}
		else
		{
			fail(std::move(kind_path), "must be a string or array of strings");
			return std::nullopt;
		}

		dsl::UsageRestriction::size_type count = 1;
		if (const auto it = usage.value().find("count");
			it != usage.value().end())
		{
			auto count_path = std::format("{}.count", path);

			if (!it.value().is_number_unsigned())
			{
				fail(std::move(count_path), "must be a unsigned integer");
				return std::nullopt;
			}

			const auto v = it.value().get<nlohmann::json::number_unsigned_t>();
			if (v == 0 || v > std::numeric_limits<dsl::UsageRestriction::size_type>::max())
			{
				fail(std::move(count_path), std::format("must greater than 0 and less than {}", std::numeric_limits<dsl::UsageRestriction::size_type>::max()));
				return std::nullopt;
			}

			count = static_cast<dsl::UsageRestriction::size_type>(v);
		}

		auto verb = dsl::RestrictionVerb::USE;
		if (const auto it = usage.value().find("verb");
			it != usage.value().end())
		{
			auto verb_path = std::format("{}.verb", path);

			if (!it.value().is_string())
			{
				fail(std::move(verb_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = it.value().get_ref<const nlohmann::json::string_t&>();
			const auto e = utility::from_string<dsl::RestrictionVerb>(text);
			if (!e.has_value())
			{
				fail(std::move(verb_path), std::format("unknown verb `{}`", text));
				return std::nullopt;
			}

			verb = *e;
		}

		return dsl::UsageRestriction{.kind = kinds, .count = count, .verb = verb};
	}

	auto CardReaderJson::read_effect_properties(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<utility::EnumMask<dsl::EffectProperty>>
	{
		if (!json.is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		utility::EnumMask<dsl::EffectProperty> result{};
		for (const auto [index, item]: json | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", path, index);

			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto property = utility::from_string<dsl::EffectProperty>(text);
			if (!property.has_value())
			{
				fail(std::move(item_path), std::format("unknown effect property `{}`", text));
				return std::nullopt;
			}

			result.add_with(*property);
		}

		return result;
	}
}
