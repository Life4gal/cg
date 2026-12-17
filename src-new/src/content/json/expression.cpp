#include <cg/content/card_reader_json.hpp>

#include <algorithm>
#include <format>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/dsl/expression_names.hpp>
#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto CardReaderJson::read_expression(const nlohmann::json& json, const dsl::TypeId expected, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		// dsl::Literal::number_type
		if (json.is_number_integer())
		{
			return read_literal_number_expression(json, path);
		}

		// dsl::Literal::boolean_type
		if (json.is_boolean())
		{
			return read_literal_boolean_expression(json, path);
		}

		// dsl::Literal::Symbol
		if (json.is_string())
		{
			return read_literal_symbol_expression(json, expected, path);
		}

		// dsl::EnumSetConstant
		if (json.is_array())
		{
			return read_enum_set_constant_expression(json, expected, path);
		}

		if (!json.is_object())
		{
			fail(path, std::format("expression must be bool/int/string/object, got `{}`", json.type_name()));
			return std::nullopt;
		}

		// dsl::BindingRef
		if (const auto it = json.find("var");
			it != json.end())
		{
			return read_binding_ref_expression(it, path);
		}

		// dsl::PrimitiveCall
		if (const auto it = json.find("call");
			it != json.end())
		{
			return read_call_expression(json, path);
		}

		// dsl::BooleanOperation
		if (const auto it = json.find(dsl::boolean_operator_names[std::to_underlying(dsl::BooleanOperator::AND)]);
			it != json.end())
		{
			return read_boolean_operation_expression(it, dsl::BooleanOperator::AND, path);
		}
		if (const auto it = json.find(dsl::boolean_operator_names[std::to_underlying(dsl::BooleanOperator::OR)]);
			it != json.end())
		{
			return read_boolean_operation_expression(it, dsl::BooleanOperator::OR, path);
		}
		if (const auto it = json.find(dsl::boolean_operator_names[std::to_underlying(dsl::BooleanOperator::NOT)]);
			it != json.end())
		{
			return read_boolean_operation_expression(it, dsl::BooleanOperator::NOT, path);
		}

		// dsl::CompareOperation
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::EQUAL)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::EQUAL, path);
		}
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::NOT_EQUAL)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::NOT_EQUAL, path);
		}
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::LESS_THAN)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::LESS_THAN, path);
		}
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::LESS_EQUAL)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::LESS_EQUAL, path);
		}
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::GREATER_THAN)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::GREATER_THAN, path);
		}
		if (const auto it = json.find(dsl::compare_operator_names[std::to_underlying(dsl::CompareOperator::GREATER_EQUAL)]);
			it != json.end())
		{
			return read_compare_operation_expression(it, dsl::CompareOperator::GREATER_EQUAL, path);
		}

		// dsl::ArithmeticOperation
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::ADD)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::ADD, path);
		}
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::SUB)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::SUB, path);
		}
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::MUL)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::MUL, path);
		}
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::DIV)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::DIV, path);
		}
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::MIN)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::MIN, path);
		}
		if (const auto it = json.find(dsl::arithmetic_operator_names[std::to_underlying(dsl::ArithmeticOperator::MAX)]);
			it != json.end())
		{
			return read_arithmetic_operation_expression(it, dsl::ArithmeticOperator::MAX, path);
		}

		fail(path, "unknown expression form");
		return std::nullopt;
	}

	auto CardReaderJson::read_literal_number_expression(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_number_integer());

		std::ignore = this;

		const auto raw = json.get<nlohmann::json::number_integer_t>();
		// if (raw < std::numeric_limits<dsl::Literal::number_type>::min() || raw > std::numeric_limits<dsl::Literal::number_type>::max())
		// {
		// 	fail(path, "Literal.integer out of int32 range");
		// 	return std::nullopt;
		// }

		return dsl::Expression{dsl::Literal{.value = static_cast<dsl::Literal::number_type>(raw)}};
	}

	auto CardReaderJson::read_literal_boolean_expression(const nlohmann::json& json, [[maybe_unused]] const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_boolean());

		std::ignore = this;

		const auto b = json.get<nlohmann::json::boolean_t>();
		return dsl::Expression{dsl::Literal{.value = b}};
	}

	auto CardReaderJson::read_literal_symbol_expression(const nlohmann::json& json, const dsl::TypeId expected, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_string());

		const auto* type = types_.get().find(expected);
		if (type == nullptr || type->symbol_resolver.symbol == nullptr || !(type->value_class == dsl::ValueClass::ENUM || type->value_class == dsl::ValueClass::SYMBOL))
		{
			fail(path, "string literal requires an enum/symbol-typed context");
			return std::nullopt;
		}

		const auto& text = json.get_ref<const nlohmann::json::string_t&>();
		const auto resolved = type->symbol_resolver.symbol(text);
		if (!resolved.has_value())
		{
			fail(path, std::format("unknown value `{}` for type `{}`", text, type->name));
			return std::nullopt;
		}

		return dsl::Expression{dsl::Literal{.value = dsl::Literal::Symbol{.type = type->id, .value = *resolved}}};
	}

	auto CardReaderJson::read_enum_set_constant_expression(const nlohmann::json& json, const dsl::TypeId expected, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_array());

		using value_type = dsl::EnumSetConstant::value_type;

		const auto* type = types_.get().find(expected);
		if (type == nullptr || type->symbol_resolver.symbol == nullptr || type->value_class != dsl::ValueClass::ENUM_SET)
		{
			fail(path, "array literal requires an enum-set-typed context");
			return std::nullopt;
		}

		value_type mask = 0;
		for (const auto [index, item]: json | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", path, index);
			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto bit = type->symbol_resolver.symbol(text);
			if (!bit.has_value() || *bit >= 64)
			{
				fail(std::move(item_path), std::format("unknown value `{}` for type `{}`", text, type->name));
				return std::nullopt;
			}

			const auto flag = value_type{1} << *bit;
			mask |= flag;
		}

		return dsl::Expression{dsl::EnumSetConstant{.type = type->id, .mask = mask}};
	}

	auto CardReaderJson::read_binding_ref_expression(
		const nlohmann::json::const_iterator& binding,
		const std::string_view path
	) noexcept -> std::optional<dsl::Expression>
	{
		auto item_path = std::format("{}.var", path);

		if (!binding.value().is_string())
		{
			fail(std::move(item_path), "must be a string");
			return std::nullopt;
		}

		const auto& text = binding.value().get_ref<const nlohmann::json::string_t&>();
		const auto id = find_binding(text);
		if (!id.has_value())
		{
			fail(std::move(item_path), std::format("unknown binding `{}`", text));
			return std::nullopt;
		}

		return dsl::Expression{dsl::BindingRef{.id = *id}};
	}

	auto CardReaderJson::read_call_expression(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Expression>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("call"));

		if (!json::only_specified_keys(json, {"call", "args"}))
		{
			fail(path, "call expression allows only `call` / `args`");
			return std::nullopt;
		}

		auto item_path = std::format("{}.call", path);

		const auto& call = json.at("call");
		if (!call.is_string())
		{
			fail(std::move(item_path), "must be a string");
			return std::nullopt;
		}

		const auto& text = call.get_ref<const nlohmann::json::string_t&>();
		const auto* def = vocabulary_.get().find(text);
		if (def == nullptr)
		{
			fail(std::move(item_path), std::format("unknown primitive `{}`", text));
			return std::nullopt;
		}

		auto args = read_call_arguments(*def, json, path);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		return dsl::Expression{dsl::PrimitiveCall{.primitive = def->primitive, .args = *std::move(args)}};
	}

	auto CardReaderJson::read_boolean_operation_expression(
		const nlohmann::json::const_iterator& operation,
		const dsl::BooleanOperator op,
		const std::string_view path
	) noexcept -> std::optional<dsl::Expression>
	{
		const auto item_path = std::format("{}.{}", path, dsl::boolean_operator_names[std::to_underlying(op)]);

		if (op == dsl::BooleanOperator::NOT)
		{
			auto operand = read_expression(operation.value(), dsl::TypeId{dsl::TypeId::invalid}, item_path);
			if (!operand.has_value())
			{
				return std::nullopt;
			}

			dsl::ExpressionList operands{};
			operands.push_back(*std::move(operand));

			return dsl::Expression{dsl::BooleanOperation{.op = dsl::BooleanOperator::NOT, .operands = std::move(operands)}};
		}

		LIBASSERT_DEBUG_ASSERT(op == dsl::BooleanOperator::AND || op == dsl::BooleanOperator::OR);

		if (!operation.value().is_array() || operation.value().size() < 2)
		{
			fail(item_path, "expects an array of >= 2 operands");
			return std::nullopt;
		}

		dsl::ExpressionList operands{};
		operands.reserve(operation.value().size());

		for (const auto [index, operand]: operation.value() | std::views::enumerate)
		{
			const auto nested_item_path = std::format("{}[{}]", item_path, index);
			auto result = read_expression(operand, dsl::TypeId{dsl::TypeId::invalid}, nested_item_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			operands.push_back(*std::move(result));
		}

		return dsl::Expression{dsl::BooleanOperation{.op = op, .operands = std::move(operands)}};
	}

	auto CardReaderJson::read_compare_operation_expression(
		const nlohmann::json::const_iterator& operation,
		const dsl::CompareOperator op,
		const std::string_view path
	) noexcept -> std::optional<dsl::Expression>
	{
		const auto item_path = std::format("{}.{}", path, dsl::compare_operator_names[std::to_underlying(op)]);

		if (!operation.value().is_array() || operation.value().size() != 2)
		{
			fail(item_path, "expects exactly 2 operands");
			return std::nullopt;
		}

		const auto left_nested_item_path = std::format("{}[0]", item_path);
		auto left_operand = read_expression(operation.value()[0], dsl::TypeId{dsl::TypeId::invalid}, left_nested_item_path);
		if (!left_operand.has_value())
		{
			return std::nullopt;
		}
		const auto right_nested_item_path = std::format("{}[1]", item_path);
		auto right_operand = read_expression(operation.value()[1], dsl::TypeId{dsl::TypeId::invalid}, right_nested_item_path);
		if (!right_operand.has_value())
		{
			return std::nullopt;
		}

		dsl::ExpressionList operands{};
		operands.reserve(2);

		operands.push_back(*std::move(left_operand));
		operands.push_back(*std::move(right_operand));

		return dsl::Expression{dsl::CompareOperation{.op = op, .operands = std::move(operands)}};
	}

	auto CardReaderJson::read_arithmetic_operation_expression(
		const nlohmann::json::const_iterator& operation,
		const dsl::ArithmeticOperator op,
		const std::string_view path
	) noexcept -> std::optional<dsl::Expression>
	{
		const auto item_path = std::format("{}.{}", path, dsl::arithmetic_operator_names[std::to_underlying(op)]);

		if (!operation.value().is_array() || operation.value().size() != 2)
		{
			fail(item_path, "expects exactly 2 operands");
			return std::nullopt;
		}

		const auto left_nested_item_path = std::format("{}[0]", item_path);
		auto left_operand = read_expression(operation.value()[0], dsl::TypeId{dsl::TypeId::invalid}, left_nested_item_path);
		if (!left_operand.has_value())
		{
			return std::nullopt;
		}
		const auto right_nested_item_path = std::format("{}[1]", item_path);
		auto right_operand = read_expression(operation.value()[1], dsl::TypeId{dsl::TypeId::invalid}, right_nested_item_path);
		if (!right_operand.has_value())
		{
			return std::nullopt;
		}

		dsl::ExpressionList operands{};
		operands.reserve(2);

		operands.push_back(*std::move(left_operand));
		operands.push_back(*std::move(right_operand));

		return dsl::Expression{dsl::ArithmeticOperation{.op = op, .operands = std::move(operands)}};
	}

	auto CardReaderJson::read_call_arguments(
		const dsl::PrimitiveDefinition& primitive,
		const nlohmann::json& json,
		const std::string_view path
	) noexcept -> std::optional<dsl::ExpressionList>
	{
		const auto args_path = std::format("{}.args", path);
		const auto args_it = json.find("args");

		if (args_it == json.end())
		{
			// 仅零参数原语允许省略args;带可选参数的原语仍必须显式给出参数对象
			if (!primitive.params.empty())
			{
				fail(args_path, std::format("primitive `{}` with non-empty parameters must explicitly specify the parameter list", primitive.name));
				return std::nullopt;
			}

			return dsl::ExpressionList{};
		}

		return read_argument_list(primitive, args_it, args_path);
	}

	auto CardReaderJson::read_argument_list(
		const dsl::PrimitiveDefinition& primitive,
		const nlohmann::json::const_iterator& args,
		const std::string_view path
	) noexcept -> std::optional<dsl::ExpressionList>
	{
		const auto item_path = std::format("{}.args", path);

		if (const auto required_params_count = static_cast<std::size_t>(std::ranges::count(primitive.params, true, &dsl::ParamDefinition::required));
			!args.value().is_object() || args.value().size() < required_params_count || args.value().size() > primitive.params.size())
		{
			fail(item_path, std::format("primitive `{}` expects [{}..{}] args, got {}", primitive.name, required_params_count, primitive.params.size(), args.value().size()));
			return std::nullopt;
		}

		std::vector<const nlohmann::json*> provided{};
		provided.resize(primitive.params.size());

		for (const auto& [key, value]: args.value().items())
		{
			const auto it = std::ranges::find(primitive.params, key, &dsl::ParamDefinition::name);
			if (it == primitive.params.end())
			{
				fail(item_path, std::format("unknown parameter `{}` for primitive `{}`", key, primitive.name));
				return std::nullopt;
			}

			const auto index = std::ranges::distance(primitive.params.begin(), it);
			if (provided[index] != nullptr)
			{
				fail(item_path, std::format("duplicate parameter `{}`", key));
				return std::nullopt;
			}

			provided[index] = &value;
		}

		dsl::ExpressionList list{};
		for (
			// 位置槽无空洞:一旦省略可选参数,其后不得再提供
			auto omitted = false;
			const auto [index, param]: primitive.params | std::views::enumerate)
		{
			const auto nested_item_path = std::format("{}.{}", item_path, param.name);

			if (provided[index] != nullptr)
			{
				if (omitted)
				{
					fail(nested_item_path, std::format("cannot omit earlier optional parameter(s) of `{}`", primitive.name));
					return std::nullopt;
				}

				auto arg = std::visit(
					utility::Overloaded
					{
							[&](const dsl::ParamDefinition::Value& value) noexcept -> std::optional<dsl::Expression>
							{
								return read_expression(*provided[index], value.type, nested_item_path);
							},
							[&](const dsl::ParamDefinition::Scoped& scoped) noexcept -> std::optional<dsl::Expression>
							{
								return read_expression(*provided[index], scoped.type, nested_item_path);
							},
					},
					param.kind
				);

				if (!arg)
				{
					return std::nullopt;
				}

				list.push_back(*std::move(arg));
			}
			else if (param.required)
			{
				fail(nested_item_path, std::format("missing required parameter `{}`", param.name));
				return std::nullopt;
			}
			else
			{
				omitted = true;
			}
		}

		return list;
	}
}
