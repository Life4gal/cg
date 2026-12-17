#include <cg/content/card_reader_json.hpp>

#include <format>
#include <functional>
#include <limits>
#include <ranges>

#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto CardReaderJson::read_summon_list(
		const nlohmann::json::const_iterator& summons,
		const std::string_view path
	) noexcept -> std::optional<dsl::SummonProcedureList>
	{
		auto summons_path = std::format("{}.summons", path);

		if (!summons.value().is_array())
		{
			fail(std::move(summons_path), "must be an array");
			return std::nullopt;
		}

		dsl::SummonProcedureList list{};
		list.reserve(summons.value().size());

		for (const auto [index, item]: summons.value() | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", summons_path, index);

			auto summon = read_summon(item, item_path);
			if (!summon.has_value())
			{
				return std::nullopt;
			}

			list.push_back(*std::move(summon));
		}

		return list;
	}

	auto CardReaderJson::read_summon(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::SummonProcedure>
	{
		if (!json.is_object())
		{
			fail(path, "must be a object");
			return std::nullopt;
		}

		auto method_path = std::format("{}.method", path);

		const auto method_it = json.find("method");
		if (method_it == json.end() || !method_it.value().is_string())
		{
			fail(std::move(method_path), "must be a string");
			return std::nullopt;
		}

		const auto do_read_procedure = [&]<typename Result>(
			auto (CardReaderJson::*f)(const nlohmann::json&, std::string_view) noexcept -> std::optional<Result>) noexcept -> std::optional<dsl::SummonProcedure>
		{
			auto procedure = std::invoke(f, this, json, path);
			if (!procedure)
			{
				return std::nullopt;
			}

			return dsl::SummonProcedure{*std::move(procedure)};
		};

		const auto& method_text = method_it.value().get_ref<const nlohmann::json::string_t&>();

		if (method_text == "fusion")
		{
			return do_read_procedure(&CardReaderJson::read_summon_fusion_procedure);
		}

		if (method_text == "synchro")
		{
			return do_read_procedure(&CardReaderJson::read_summon_synchro_procedure);
		}

		if (method_text == "xyz")
		{
			return do_read_procedure(&CardReaderJson::read_summon_xyz_procedure);
		}

		if (method_text == "link")
		{
			return do_read_procedure(&CardReaderJson::read_summon_link_procedure);
		}

		if (method_text == "ritual")
		{
			return do_read_procedure(&CardReaderJson::read_summon_ritual_procedure);
		}

		if (method_text == "special")
		{
			return do_read_procedure(&CardReaderJson::read_summon_rule_special_procedure);
		}

		fail(std::move(method_path), std::format("unknown summon method `{}`", method_text));
		return std::nullopt;
	}

	auto CardReaderJson::read_summon_fusion_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::FusionProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "fusion");

		if (!json::only_specified_keys(json, {"method", "materials"}))
		{
			fail(path, "allows only `method` / `materials`");
			return std::nullopt;
		}

		auto materials_path = std::format("{}.materials", path);

		dsl::MaterialSpecList materials{};
		if (const auto it = json.find("materials");
			it != json.end())
		{
			if (!it.value().is_array())
			{
				fail(std::move(materials_path), "must be an array");
				return std::nullopt;
			}

			materials.reserve(it.value().size());

			for (const auto [index, item]: it.value() | std::views::enumerate)
			{
				auto item_path = std::format("{}[{}]", materials_path, index);

				auto material = read_summon_fusion_procedure_material(item, item_path);
				if (!material.has_value())
				{
					return std::nullopt;
				}

				materials.push_back(*std::move(material));
			}
		}

		return dsl::FusionProcedure{.materials = std::move(materials)};
	}

	auto CardReaderJson::read_summon_fusion_procedure_material(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::MaterialSpec>
	{
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json.is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(json, {"card", "filter", "count"}))
		{
			fail(path, "allows only `card` / `filter` / `count`");
			return std::nullopt;
		}

		auto card_path = std::format("{}.card", path);
		const auto filter_path = std::format("{}.filter", path);

		const auto card_it = json.find("card");
		const auto filter_it = json.find("filter");

		const auto has_card = card_it != json.end();
		const auto has_filter = filter_it != json.end();

		if (has_card == has_filter)
		{
			fail(path, "needs exactly one of `card` / `filter`");
			return std::nullopt;
		}

		dsl::MaterialSpec::selector_type selector{};
		if (has_card)
		{
			if (!card_it.value().is_number_unsigned())
			{
				fail(std::move(card_path), "must be an unsigned integer");
				return std::nullopt;
			}

			const auto card = card_it.value().get<nlohmann::json::number_unsigned_t>();
			if (card > std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max())
			{
				fail(std::move(card_path), std::format("must less than {}", std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max()));
				return std::nullopt;
			}

			selector = static_cast<domain::CardCode>(static_cast<std::underlying_type_t<domain::CardCode>>(card));
		}
		else if (has_filter)
		{
			auto filter = read_summon_material_expression(filter_it.value(), filter_path);
			if (!filter.has_value())
			{
				return std::nullopt;
			}

			selector = *std::move(filter);
		}
		else
		{
			std::unreachable();
		}

		dsl::MaterialSpec::size_type count = 1;
		if (const auto it = json.find("count");
			it != json.end())
		{
			auto count_path = std::format("{}.count", path);

			if (!it.value().is_number_unsigned())
			{
				fail(std::move(count_path), "must be an unsigned integer");
				return std::nullopt;
			}

			const auto v = it.value().get<nlohmann::json::number_unsigned_t>();
			if (v == 0 || v > std::numeric_limits<dsl::MaterialSpec::size_type>::max())
			{
				fail(std::move(count_path), std::format("must greater than 0 and less than {}", std::numeric_limits<dsl::MaterialSpec::size_type>::max()));
				return std::nullopt;
			}

			count = static_cast<dsl::MaterialSpec::size_type>(v);
		}

		return dsl::MaterialSpec{.selector = std::move(selector), .count = count};
	}

	auto CardReaderJson::read_summon_synchro_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::SynchroProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "synchro");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"method", "tuner", "non_tuner"}))
		{
			fail(path, "allows only `method` / `tuner` / `non_tuner`");
			return std::nullopt;
		}

		const auto tuner_path = std::format("{}.tuner", path);
		const auto non_tuner_path = std::format("{}.non_tuner", path);

		const auto tuner_it = json.find("tuner");
		const auto non_tuner_it = json.find("non_tuner");

		if (tuner_it == json.end() || non_tuner_it == json.end())
		{
			fail(path, "synchro requires `tuner` / `non_tuner`");
			return std::nullopt;
		}

		auto tuner = read_summon_material_expression(tuner_it.value(), tuner_path);
		if (!tuner.has_value())
		{
			return std::nullopt;
		}
		auto non_tuner = read_summon_material_expression(non_tuner_it.value(), non_tuner_path);
		if (!non_tuner.has_value())
		{
			return std::nullopt;
		}

		return dsl::SynchroProcedure{.tuner = *std::move(tuner), .non_tuner = *std::move(non_tuner)};
	}

	auto CardReaderJson::read_summon_xyz_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::XyzProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "xyz");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"method", "material", "count"}))
		{
			fail(path, "allows only `method` / `material` / `count`");
			return std::nullopt;
		}

		const auto material_path = std::format("{}.material", path);

		const auto material_it = json.find("material");
		if (material_it == json.end())
		{
			fail(path, "xyz requires `material`");
			return std::nullopt;
		}
		auto material = read_summon_material_expression(material_it.value(), material_path);
		if (!material.has_value())
		{
			return std::nullopt;
		}

		dsl::XyzProcedure::size_type count = 0;
		if (const auto it = json.find("count");
			it != json.end())
		{
			auto count_path = std::format("{}.count", path);

			if (!it.value().is_number_unsigned())
			{
				fail(std::move(count_path), "must be an unsigned integer");
				return std::nullopt;
			}

			const auto v = it.value().get<nlohmann::json::number_unsigned_t>();
			if (v == 0 || v > std::numeric_limits<dsl::XyzProcedure::size_type>::max())
			{
				fail(std::move(count_path), std::format("must greater than 0 and less than {}", std::numeric_limits<dsl::XyzProcedure::size_type>::max()));
				return std::nullopt;
			}

			count = static_cast<dsl::XyzProcedure::size_type>(v);
		}

		return dsl::XyzProcedure{.material = *std::move(material), .count = count};
	}

	auto CardReaderJson::read_summon_link_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::LinkProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "link");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"method", "material", "count"}))
		{
			fail(path, "allows only `method` / `material` / `count`");
			return std::nullopt;
		}

		const auto material_path = std::format("{}.material", path);

		const auto material_it = json.find("material");
		if (material_it == json.end())
		{
			fail(path, "link requires `material`");
			return std::nullopt;
		}
		auto material = read_summon_material_expression(material_it.value(), material_path);
		if (!material.has_value())
		{
			return std::nullopt;
		}

		dsl::LinkProcedure::size_type count = 0;
		if (const auto it = json.find("count"); it != json.end())
		{
			auto count_path = std::format("{}.count", path);

			if (!it.value().is_number_unsigned())
			{
				fail(std::move(count_path), "must be an unsigned integer");
				return std::nullopt;
			}

			const auto v = it.value().get<nlohmann::json::number_unsigned_t>();
			if (v == 0 || v > std::numeric_limits<dsl::LinkProcedure::size_type>::max())
			{
				fail(std::move(count_path), std::format("must greater than 0 and less than {}", std::numeric_limits<dsl::LinkProcedure::size_type>::max()));
				return std::nullopt;
			}

			count = static_cast<dsl::LinkProcedure::size_type>(v);
		}

		return dsl::LinkProcedure{.material = *std::move(material), .count = count};
	}

	auto CardReaderJson::read_summon_ritual_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::RitualProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "ritual");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool") && types_.get().contains("int"));

		if (!json::only_specified_keys(json, {"method", "material", "level"}))
		{
			fail(path, "allows only `method` / `material` / `level`");
			return std::nullopt;
		}

		const auto material_path = std::format("{}.material", path);
		const auto level_path = std::format("{}.level", path);

		const auto material_it = json.find("material");
		const auto level_it = json.find("level");

		if (material_it == json.end() || level_it == json.end())
		{
			fail(path, "ritual requires `material` / `level`");
			return std::nullopt;
		}

		auto material = read_summon_material_expression(material_it.value(), material_path);
		if (!material.has_value())
		{
			return std::nullopt;
		}
		auto level = read_expression(level_it.value(), types_.get().find("int")->id, level_path);
		if (!level.has_value())
		{
			return std::nullopt;
		}

		return dsl::RitualProcedure{.material = *std::move(material), .level = *std::move(level)};
	}

	auto CardReaderJson::read_summon_rule_special_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::RuleSpecialProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "special");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"method", "condition", "cost", "source_zones", "once_per_turn"}))
		{
			fail(path, "allows only `method` / `condition` / `cost` / `source_zones` / `once_per_turn`");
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

		bool once_per_turn = false;
		if (const auto it = json.find("once_per_turn");
			it != json.end())
		{
			auto once_per_turn_path = std::format("{}.once_per_turn", path);

			if (!it.value().is_boolean())
			{
				fail(std::move(once_per_turn_path), "must be a boolean");
				return std::nullopt;
			}

			once_per_turn = it.value().get<bool>();
		}

		utility::EnumMask<domain::Zone> source_zones{};
		if (const auto it = json.find("source_zones");
			it != json.end())
		{
			auto source_zones_path = std::format("{}.source_zones", path);

			if (!it.value().is_array())
			{
				fail(std::move(source_zones_path), "must be an array");
				return std::nullopt;
			}

			for (const auto [index, item]: it.value() | std::views::enumerate)
			{
				auto item_path = std::format("{}[{}]", source_zones_path, index);

				if (!item.is_string())
				{
					fail(std::move(item_path), "must be a string");
					return std::nullopt;
				}

				const auto& text = item.get_ref<const nlohmann::json::string_t&>();
				const auto zone = utility::from_string<domain::Zone>(text);
				if (!zone.has_value())
				{
					fail(std::move(item_path), "unknown zone");
					return std::nullopt;
				}

				source_zones.add_with(*zone);
			}
		}

		return dsl::RuleSpecialProcedure
		{
				.condition = std::move(condition),
				.cost = std::move(cost),
				.source_zones = source_zones,
				.once_per_turn = once_per_turn,
		};
	}

	auto CardReaderJson::read_summon_material_expression(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool") && types_.get().contains("card"));

		return read_expression(json, types_.get().find("bool")->id, path);
	}
}
