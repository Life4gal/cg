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
		if (!summons.value().is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		dsl::SummonProcedureList list{};
		list.reserve(summons.value().size());

		for (const auto [index, item]: summons.value() | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", path, index);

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

		if (method_text == "xyz" || method_text == "xyz_overlay")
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

		if (!json::only_specified_keys(json, {"method", "tuner", "non_tuner", "min_non_tuners", "max_non_tuners"}))
		{
			fail(path, "unexpected synchro procedure field");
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

		dsl::SynchroProcedure::size_type min_non_tuners = 1;
		std::optional<dsl::SynchroProcedure::size_type> max_non_tuners = std::nullopt;
		for (const std::string_view name: {"min_non_tuners", "max_non_tuners"})
		{
			using size_type = dsl::SynchroProcedure::size_type;

			const auto it = json.find(name);
			if (it == json.end())
			{
				continue;
			}

			if (!it.value().is_number_unsigned() || !std::in_range<size_type>(it.value().get<std::uint64_t>()))
			{
				fail(std::format("{}.{}", path, name), "invalid material count");
				return std::nullopt;
			}

			if (name == "min_non_tuners")
			{
				min_non_tuners = it.value().get<size_type>();
			}
			else
			{
				max_non_tuners = it.value().get<size_type>();
			}
		}

		return dsl::SynchroProcedure
		{
				.tuner = *std::move(tuner),
				.non_tuner = *std::move(non_tuner),
				.min_non_tuners = min_non_tuners,
				.max_non_tuners = max_non_tuners
		};
	}

	auto CardReaderJson::read_summon_xyz_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::XyzProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string());
		LIBASSERT_DEBUG_ASSERT(json.at("method").get_ref<const nlohmann::json::string_t&>() == "xyz" || json.at("method").get_ref<const nlohmann::json::string_t&>() == "xyz_overlay");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		const auto is_overlay = json.at("method") == "xyz_overlay";

		if (is_overlay)
		{
			if (!json::only_specified_keys(json, {"method", "material", "once_per_turn"}))
			{
				fail(path, "allows only `method` / `material` / `once_per_turn`");
				return std::nullopt;
			}
		}
		else
		{
			if (!json::only_specified_keys(json, {"method", "material", "level", "count"}))
			{
				fail(path, "allows only `method` / `material` / `level` / `count`");
				return std::nullopt;
			}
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

		// 叠放超量
		if (is_overlay)
		{
			bool once_per_turn = true;
			if (const auto it = json.find("once_per_turn");
				it != json.end())
			{
				if (!it.value().is_boolean())
				{
					fail(path, "once_per_turn must be a boolean");
					return std::nullopt;
				}

				once_per_turn = it.value().get<bool>();
			}

			return dsl::XyzProcedure
			{
					.material = *std::move(material),
					.method = dsl::XyzProcedure::Overlay{.once_per_turn = once_per_turn}
			};
		}

		// 常规超量
		std::underlying_type_t<domain::LevelRank> level;
		dsl::XyzProcedure::size_type count;

		if (const auto it = json.find("level");
			it == json.end() ||
			!it.value().is_number_unsigned() ||
			!std::in_range<std::underlying_type_t<domain::LevelRank>>(it.value().get<std::uint64_t>())
		)
		{
			fail(path, "xyz requires positive level");
			return std::nullopt;
		}
		else
		{
			level = it.value().get<std::underlying_type_t<domain::LevelRank>>();
		}

		if (const auto it = json.find("count");
			it == json.end() ||
			!it.value().is_number_unsigned() ||
			!std::in_range<dsl::XyzProcedure::size_type>(it.value().get<std::uint64_t>())
		)
		{
			fail(path, "xyz requires positive count");
			return std::nullopt;
		}
		else
		{
			count = it.value().get<dsl::XyzProcedure::size_type>();
		}

		return dsl::XyzProcedure
		{
				.material = *std::move(material),
				.method = dsl::XyzProcedure::Standard{.level = static_cast<domain::LevelRank>(level), .count = count}
		};
	}

	auto CardReaderJson::read_summon_link_procedure(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::LinkProcedure>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("method") && json.at("method").is_string() && json.at("method").get_ref<const nlohmann::json::string_t&>() == "link");
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"method", "material", "min_materials", "max_materials"}))
		{
			fail(path, "allows only `method` / `material` / `min_materials` / `max_materials`");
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

		// using size_type = dsl::LinkProcedure::size_type;
		dsl::LinkProcedure result{.material = *std::move(material), .min_materials = 0, .max_materials = std::nullopt};
		for (const std::string_view name: {"min_materials", "max_materials"})
		{
			const auto it = json.find(name);
			if (it == json.end() && name == "max_materials")
			{
				continue;
			}

			if (
				it == json.end() ||
				!it.value().is_number_unsigned() ||
				!std::in_range<dsl::LinkProcedure::size_type>(it.value().get<std::uint64_t>())
			)
			{
				fail(std::format("{}.{}", path, name), "invalid material count");
				return std::nullopt;
			}

			if (name == "min_materials")
			{
				result.min_materials = it.value().get<dsl::LinkProcedure::size_type>();
			}
			else
			{
				result.max_materials = it.value().get<dsl::LinkProcedure::size_type>();
			}
		}

		return result;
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

		if (!json::only_specified_keys(json, {"method", "condition", "inputs", "cost", "source_zones", "once_per_turn"}))
		{
			fail(path, "allows only `method` / `condition` / `inputs` / `cost` / `source_zones` / `once_per_turn`");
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

		scopes_.emplace_back();
		auto spec = read_special_summon_spec(json, path);
		scopes_.pop_back();
		if (!spec)
		{
			return std::nullopt;
		}

		return dsl::RuleSpecialProcedure{.spec = *std::move(spec), .once_per_turn = once_per_turn};
	}

	auto CardReaderJson::read_summon_procedure_input(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::ProcedureInput>
	{
		if (!json.is_object() || !json.contains("type") || json.at("type") != "cards")
		{
			fail(std::format("{}.type", path), "expected a cards input");
			return std::nullopt;
		}

		auto binding_path = std::format("{}.bind", path);

		const auto name = json.find("bind");
		if (name == json.end() || !name->is_string() || name->get_ref<const std::string&>().empty())
		{
			fail(std::move(binding_path), "expected a non-empty binding name");
			return std::nullopt;
		}

		// 输入声明使用扁平字段,按选卡签名读成与原语共用的位置参数
		auto args = json;
		args.erase("type");
		args.erase("bind");
		if (args.contains("exclude_source") && !args.contains("filter"))
		{
			args["filter"] = true;
		}
		const auto& selection = *vocabulary_.get().find(dsl::Primitive::PICK_COST);
		auto cards = read_argument_list(selection, args, path);
		if (!cards)
		{
			return std::nullopt;
		}

		// 先读表达式再声明,本项只能引用已经声明过的输入
		const auto binding = declare_binding(*name, binding_path);
		if (!binding)
		{
			return std::nullopt;
		}

		return dsl::ProcedureInput{.binding = *binding, .cards = *std::move(cards)};
	}

	auto CardReaderJson::read_special_summon_spec(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::SpecialSummonSpec>
	{
		dsl::SpecialSummonSpec spec{};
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

				spec.source_zones.add_with(*zone);
			}
		}

		if (const auto it = json.find("condition");
			it != json.end())
		{
			spec.condition = read_expression(*it, types_.get().find("bool")->id, std::format("{}.condition", path));
			if (!spec.condition)
			{
				return std::nullopt;
			}
		}

		if (const auto inputs = json.find("inputs");
			inputs != json.end())
		{
			if (!inputs->is_array())
			{
				fail(std::format("{}.inputs", path), "must be an array");
				return std::nullopt;
			}
			spec.inputs.reserve(inputs->size());
			for (const auto [index, item]: *inputs | std::views::enumerate)
			{
				auto input = read_summon_procedure_input(item, std::format("{}.inputs[{}]", path, index));
				if (!input)
				{
					return std::nullopt;
				}
				spec.inputs.push_back(*std::move(input));
			}
		}

		if (const auto cost = json.find("cost");
			cost != json.end())
		{
			auto statements = read_statement_list(*cost, std::format("{}.cost", path));
			if (!statements)
			{
				return std::nullopt;
			}

			spec.cost = *std::move(statements);
		}

		return spec;
	}

	auto CardReaderJson::read_summon_material_expression(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool") && types_.get().contains("card"));

		return read_expression(json, types_.get().find("bool")->id, path);
	}
}
