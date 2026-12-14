#include <cg/content/card_reader_json.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/dsl/expression_names.hpp>
#include <cg/content/archetype.hpp>
#include <cg/content/types.hpp>
#include <cg/content/state_registry.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	namespace
	{
		// 只对怪兽有意义的标签
		constexpr utility::EnumMask monster_only_tags
		{
				domain::CardSubtype::FLIP,
				domain::CardSubtype::SPECIAL_SUMMON,
				domain::CardSubtype::EFFECT,
				domain::CardSubtype::FUSION,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::PENDULUM,
				domain::CardSubtype::LINK,
				domain::CardSubtype::TRAP_MONSTER,
				domain::CardSubtype::TOKEN_MONSTER,
				domain::CardSubtype::SPIRIT,
				domain::CardSubtype::UNION,
				domain::CardSubtype::GEMINI,
				domain::CardSubtype::TUNER,
				domain::CardSubtype::TOON,
		};

		// 只对魔法有意义的标签(RITUAL/NORMAL魔法怪兽都可以用)
		constexpr utility::EnumMask spell_only_tags
		{
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
		};

		// 只对陷阱有意义的标签
		constexpr utility::EnumMask trap_only_tags
		{
				domain::CardSubtype::COUNTER,
		};

		// 怪兽不能带的标签(魔法/陷阱专属 + 永续)
		constexpr utility::EnumMask monster_forbidden_tags
		{
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
				domain::CardSubtype::COUNTER,
		};

		// 魔法卡的"类别"标签互斥
		constexpr utility::EnumMask spell_exclusive_tags
		{
				domain::CardSubtype::NORMAL,
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
				domain::CardSubtype::RITUAL,
		};

		// 陷阱不能带的标签
		constexpr utility::EnumMask trap_forbidden_tags
		{
				domain::CardSubtype::RITUAL,
		};

		// 陷阱卡的"类别"标签互斥
		constexpr utility::EnumMask trap_exclusive_tags
		{
				domain::CardSubtype::NORMAL,
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::COUNTER,
		};

		// 检查json中的key都在keys列表中
		[[nodiscard]] auto only_specified_keys(const nlohmann::json& json, const std::initializer_list<std::string_view> keys) noexcept -> bool
		{
			for (const auto& [key, _]: json.items())
			{
				if (!std::ranges::contains(keys, key))
				{
					return false;
				}
			}

			return true;
		}
	}

	auto CardReaderJson::fail(std::string path, std::string message) noexcept -> void
	{
		diagnostics_.emplace_back(std::move(path), std::move(message));
	}

	auto CardReaderJson::fail(const std::string_view path, std::string message) noexcept -> void
	{
		fail(std::string{path}, std::move(message));
	}

	auto CardReaderJson::contains_binding(const std::string_view name) const noexcept -> bool
	{
		for (const auto& scope: scopes_ | std::views::reverse)
		{
			if (scope.contains(name))
			{
				return true;
			}
		}

		return false;
	}

	auto CardReaderJson::find_binding(const std::string_view name) const noexcept -> std::optional<dsl::BindingId>
	{
		for (const auto& scope: scopes_ | std::views::reverse)
		{
			const auto it = scope.find(name);
			if (it == scope.end())
			{
				continue;
			}

			return it->second;
		}

		return std::nullopt;
	}

	auto CardReaderJson::generate_binding_id() noexcept -> dsl::BindingId
	{
		const auto current = binding_id_;
		binding_id_ += 1;

		return dsl::BindingId{current};
	}

	auto CardReaderJson::read_statement_list(const nlohmann::json& json, const dsl::Phase phase, const std::string_view path) noexcept -> std::optional<dsl::StatementList>
	{
		if (!json.is_array())
		{
			fail(path, "statement list must be an array");
			return std::nullopt;
		}

		dsl::StatementList list{};
		list.reserve(json.size());

		for (const auto [index, item]: json | std::views::enumerate)
		{
			const auto item_path = std::format("{}[{}]", path, index);

			auto statement = read_statement(item, phase, item_path);
			if (!statement.has_value())
			{
				return std::nullopt;
			}

			list.push_back(*std::move(statement));
		}

		return list;
	}

	auto CardReaderJson::read_statement(const nlohmann::json& json, const dsl::Phase phase, const std::string_view path) noexcept -> std::optional<dsl::Statement>
	{
		if (!json.is_object())
		{
			fail(path, "statement must be an object");
			return std::nullopt;
		}

		auto conjunction = dsl::Conjunction::NONE;
		if (const auto it = json.find("conjunction");
			it != json.end())
		{
			const auto c = read_statement_conjunction(it, path);
			if (!c.has_value())
			{
				return std::nullopt;
			}

			conjunction = *c;
		}

		if (json.contains("call"))
		{
			auto body = read_call_statement_body(json, phase, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{.conjunction = conjunction, .body = *std::move(body)};
		}

		if (json.contains("guard"))
		{
			auto body = read_guard_statement_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{.conjunction = conjunction, .body = *std::move(body)};
		}

		if (json.contains("if"))
		{
			auto body = read_if_statement_body(json, phase, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{.conjunction = conjunction, .body = *std::move(body)};
		}

		if (json.contains("foreach"))
		{
			auto body = read_foreach_statement_body(json, phase, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{.conjunction = conjunction, .body = *std::move(body)};
		}

		fail(path, "unknown statement form");
		return std::nullopt;
	}

	auto CardReaderJson::read_statement_conjunction(
		const nlohmann::json::const_iterator& conjunction,
		const std::string_view path
	) noexcept -> std::optional<dsl::Conjunction>
	{
		auto item_path = std::format("{}.conjunction", path);

		if (!conjunction.value().is_string())
		{
			fail(std::move(item_path), "must be a string");
			return std::nullopt;
		}

		const auto& text = conjunction.value().get_ref<const nlohmann::json::string_t&>();
		const auto c = utility::from_string<dsl::Conjunction>(text);
		if (!c.has_value())
		{
			fail(std::move(item_path), std::format("unknown conjunction `{}`", text));
			return std::nullopt;
		}

		return c;
	}

	auto CardReaderJson::read_call_statement_body(const nlohmann::json& json, const dsl::Phase phase, const std::string_view path) noexcept -> std::optional<dsl::ActionCall>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("call"));
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("void"));

		if (!only_specified_keys(json, {"call", "args", "bind", "conjunction"}))
		{
			fail(path, "call statement allows on `call` / `args` / `bind` / `conjunction`");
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
		const auto* def = Vocabulary::instance().find(text);
		if (def == nullptr)
		{
			fail(std::move(item_path), std::format("unknown primitive `{}`", text));
			return std::nullopt;
		}

		if (def->kind != dsl::PrimitiveKind::SELECT && def->kind != dsl::PrimitiveKind::ACTION && def->kind != dsl::PrimitiveKind::CONTROL && def->kind != dsl::PrimitiveKind::STATIC)
		{
			fail(std::move(item_path), std::format("primitive `{}` is not usable as a statement", text));
			return std::nullopt;
		}

		if (!def->phases.contains(phase))
		{
			fail(std::move(item_path), std::format("primitive `{}` is not usable in the `{}` phase", text, utility::to_string(phase)));
			return std::nullopt;
		}

		auto args = read_call_arguments(*def, json, path);
		if (!args.has_value())
		{
			return std::nullopt;
		}

		std::optional<dsl::BindingId> binding;
		if (const auto it = json.find("bind");
			it != json.end())
		{
			auto binding_path = std::format("{}.bind", path);

			// 无返回值的动作不会在效果帧中写入绑定,读取时就拒绝这类引用
			if (def->returns == TypeRegistry::instance().find("void")->id)
			{
				fail(std::move(binding_path), std::format("cannot bind the void result of `{}`", text));
				return std::nullopt;
			}

			if (!it.value().is_string())
			{
				fail(std::move(binding_path), "must be a string");
				return std::nullopt;
			}

			const auto& binding_name = it.value().get_ref<const nlohmann::json::string_t&>();
			if (contains_binding(binding_name))
			{
				fail(std::move(binding_path), std::format("duplicate bind `{}` (shadowing forbidden)", binding_name));
				return std::nullopt;
			}

			const auto id = generate_binding_id();
			scopes_.back().emplace(binding_name, id);
			binding = id;
		}

		return dsl::ActionCall{.primitive = def->primitive, .args = *std::move(args), .binding = binding};
	}

	auto CardReaderJson::read_guard_statement_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Guard>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("guard"));
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"guard", "conjunction"}))
		{
			fail(path, "guard allows only `guard` / `conjunction`");
			return std::nullopt;
		}

		const auto guard_path = std::format("{}.guard", path);

		const auto guard_it = json.find("guard");
		auto condition = read_expression(guard_it.value(), TypeRegistry::instance().find("bool")->id, guard_path);
		if (!condition.has_value())
		{
			return std::nullopt;
		}

		return dsl::Guard{.condition = *std::move(condition)};
	}

	auto CardReaderJson::read_if_statement_body(const nlohmann::json& json, const dsl::Phase phase, const std::string_view path) noexcept -> std::optional<dsl::If>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("if"));
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"if", "then", "else", "conjunction"}))
		{
			fail(path, "if allows only `if` / `then` / `else` / `conjunction`");
			return std::nullopt;
		}

		const auto if_path = std::format("{}.if", path);

		const auto if_it = json.find("if");
		auto condition = read_expression(if_it.value(), TypeRegistry::instance().find("bool")->id, if_path);
		if (!condition.has_value())
		{
			return std::nullopt;
		}

		dsl::StatementList then_body;
		if (const auto it = json.find("then");
			it != json.end())
		{
			const auto then_path = std::format("{}.then", path);

			scopes_.emplace_back();
			auto list = read_statement_list(it.value(), phase, then_path);
			scopes_.pop_back();

			if (!list.has_value())
			{
				return std::nullopt;
			}

			then_body = *std::move(list);
		}

		dsl::StatementList else_body;
		if (const auto it = json.find("else");
			it != json.end())
		{
			const auto else_path = std::format("{}.else", path);

			scopes_.emplace_back();
			auto list = read_statement_list(it.value(), phase, else_path);
			scopes_.pop_back();

			if (!list.has_value())
			{
				return std::nullopt;
			}

			else_body = *std::move(list);
		}

		return dsl::If{.condition = *std::move(condition), .then_body = std::move(then_body), .else_body = std::move(else_body)};
	}

	auto CardReaderJson::read_foreach_statement_body(const nlohmann::json& json, const dsl::Phase phase, const std::string_view path) noexcept -> std::optional<dsl::ForEach>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("foreach"));
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("group"));

		if (!only_specified_keys(json, {"foreach", "as", "do", "conjunction"}))
		{
			fail(path, "foreach allows only `foreach` / `as` / `do` / `conjunction`");
			return std::nullopt;
		}

		const auto foreach_path = std::format("{}.foreach", path);
		const auto as_path = std::format("{}.as", path);

		const auto foreach_it = json.find("foreach");
		const auto as_it = json.find("as");

		if (as_it == json.end() || !as_it.value().is_string())
		{
			fail(as_path, "must be a string");
			return std::nullopt;
		}

		auto group = read_expression(foreach_it.value(), TypeRegistry::instance().find("group")->id, foreach_path);
		if (!group.has_value())
		{
			return std::nullopt;
		}

		const auto& name = as_it.value().get_ref<const nlohmann::json::string_t&>();
		if (contains_binding(name))
		{
			fail(as_path, std::format("duplicate binding `{}` (shadowing forbidden)", name));
			return std::nullopt;
		}

		const auto binding_id = generate_binding_id();
		auto& scope = scopes_.emplace_back();
		scope.emplace(name, binding_id);

		dsl::StatementList body;
		if (const auto do_it = json.find("do");
			do_it != json.end())
		{
			const auto do_path = std::format("{}.do", path);

			auto list = read_statement_list(do_it.value(), phase, do_path);
			if (!list.has_value())
			{
				scopes_.pop_back();
				return std::nullopt;
			}

			body = *std::move(list);
		}

		scopes_.pop_back();

		return dsl::ForEach{.group = *std::move(group), .binding = binding_id, .body = std::move(body)};
	}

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

		const auto* type = TypeRegistry::instance().find(expected);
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

		const auto* type = TypeRegistry::instance().find(expected);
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

		if (!only_specified_keys(json, {"call", "args"}))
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
		const auto* def = Vocabulary::instance().find(text);
		if (def == nullptr)
		{
			fail(std::move(item_path), std::format("unknown primitive `{}`", text));
			return std::nullopt;
		}

		if (def->kind != dsl::PrimitiveKind::PREDICATE && def->kind != dsl::PrimitiveKind::QUERY)
		{
			fail(std::move(item_path), std::format("primitive `{}` is not usable in an expression", text));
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

	auto CardReaderJson::reject_tags(const utility::EnumMask<domain::CardSubtype> tags, const utility::EnumMask<domain::CardSubtype> forbidden, const std::string_view path) noexcept -> bool
	{
		return std::ranges::all_of(
			forbidden,
			[this, tags, path](const domain::CardSubtype tag) noexcept -> bool
			{
				if (tags.contains(tag))
				{
					fail(path, std::format("tag `{}` is not allowed for this card kind", utility::to_string(tag)));
					return false;
				}

				return true;
			}
		);
	}

	auto CardReaderJson::reject_multiple_tags(const utility::EnumMask<domain::CardSubtype> tags, const utility::EnumMask<domain::CardSubtype> exclusive, const std::string_view path) noexcept -> bool
	{
		std::size_t count = 0;
		domain::CardSubtype first{};

		for (const auto tag: exclusive)
		{
			if (tags.contains(tag))
			{
				if (count == 0)
				{
					first = tag;
				}

				++count;
			}
		}

		if (count > 1)
		{
			fail(path, std::format("tags `{}` and others are mutually exclusive", utility::to_string(first)));
			return false;
		}

		return true;
	}

	auto CardReaderJson::read_identity(domain::CardCode code, const nlohmann::json::const_iterator& identity, const std::string_view path) noexcept -> std::optional<dsl::CardIdentity>
	{
		if (!identity.value().is_object())
		{
			fail(path, "identity must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(identity.value(), {"monster", "spell", "trap", "archetypes", "code_list"}))
		{
			fail(path, "identity has unknown field");
			return std::nullopt;
		}

		const auto monster_it = identity.value().find("monster");
		const auto spell_it = identity.value().find("spell");
		const auto trap_it = identity.value().find("trap");

		// 三种卡有且只有一种数据块
		if (
			const auto present =
					static_cast<int>(monster_it != identity.value().end()) +
					static_cast<int>(spell_it != identity.value().end()) +
					static_cast<int>(trap_it != identity.value().end());
			present != 1
		)
		{
			fail(std::format("{}.monster/spell/trap", path), "requires exactly one of `monster` / `spell` / `trap`");
			return std::nullopt;
		}

		// 子类型在各自的种类块内声明(monster/spell/trap.tags)
		utility::EnumMask<domain::CardSubtype> subtypes;

		dsl::CardIdentity::Kind kind{};
		if (monster_it != identity.value().end())
		{
			auto monster = read_identity_monster(monster_it, path, subtypes);
			if (!monster.has_value())
			{
				return std::nullopt;
			}

			kind = *monster;
		}
		else if (spell_it != identity.value().end())
		{
			auto spell = read_identity_spell(spell_it, path, subtypes);
			if (!spell.has_value())
			{
				return std::nullopt;
			}

			kind = *spell;
		}
		else if (trap_it != identity.value().end())
		{
			auto trap = read_identity_trap(trap_it, path, subtypes);
			if (!trap.has_value())
			{
				return std::nullopt;
			}

			kind = *trap;
		}
		else
		{
			std::unreachable();
		}

		std::vector<dsl::ArchetypeId> archetypes;
		if (const auto it = identity.value().find("archetypes");
			it != identity.value().end())
		{
			auto result = read_identity_archetypes(it, path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			archetypes = *std::move(result);
		}

		std::vector<domain::CardCode> code_list;
		if (const auto it = identity.value().find("code_list");
			it != identity.value().end())
		{
			auto result = read_identity_code_list(it, path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			code_list = *std::move(result);
		}

		return dsl::CardIdentity
		{
				code,
				kind,
				subtypes,
				std::move(archetypes),
				std::move(code_list),
		};
	}

	auto CardReaderJson::read_identity_monster(
		const nlohmann::json::const_iterator& monster,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Monster>
	{
		auto monster_path = std::format("{}.monster", path);

		auto tags_path = std::format("{}.tags", monster_path);
		auto attribute_path = std::format("{}.attribute", monster_path);
		auto race_path = std::format("{}.race", monster_path);
		auto level_path = std::format("{}.level", monster_path);
		auto attack_path = std::format("{}.attack", monster_path);
		auto defense_path = std::format("{}.defense", monster_path);
		auto pendulum_scale_path = std::format("{}.pendulum", monster_path);
		auto link_marker_path = std::format("{}.link_marker", monster_path);

		if (!monster.value().is_object())
		{
			fail(std::move(monster_path), "must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(monster.value(), {"tags", "attribute", "race", "level", "attack", "defense", "pendulum", "link_marker"}))
		{
			fail(std::move(monster_path), "invalid monster block");
			return std::nullopt;
		}

		if (const auto it = monster.value().find("tags");
			it != monster.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		const auto attribute_it = monster.value().find("attribute");
		if (attribute_it == monster.value().end() || !attribute_it.value().is_string())
		{
			fail(std::move(attribute_path), "must be a string");
			return std::nullopt;
		}
		const auto& attribute_text = attribute_it.value().get_ref<const nlohmann::json::string_t&>();
		const auto attribute = utility::from_string<domain::Attribute>(attribute_text);
		if (!attribute.has_value())
		{
			fail(std::move(attribute_path), "unknown attribute");
			return std::nullopt;
		}

		const auto race_it = monster.value().find("race");
		if (race_it == monster.value().end() || !race_it.value().is_string())
		{
			fail(std::move(race_path), "must be a string");
			return std::nullopt;
		}
		const auto& race_text = race_it.value().get_ref<const nlohmann::json::string_t&>();
		const auto race = utility::from_string<domain::Race>(race_text);
		if (!race.has_value())
		{
			fail(std::move(race_path), "unknown race");
			return std::nullopt;
		}

		const auto level_it = monster.value().find("level");
		if (level_it == monster.value().end() || !level_it.value().is_number_unsigned())
		{
			fail(std::move(level_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto level = level_it.value().get<nlohmann::json::number_unsigned_t>();
		// 等级 => 12
		// 阶级 => 13
		if (level > 13)
		{
			fail(std::move(level_path), "cannot greater than 13");
			return std::nullopt;
		}

		const auto attack_it = monster.value().find("attack");
		if (attack_it == monster.value().end() || !attack_it.value().is_number_unsigned())
		{
			fail(std::move(attack_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto attack = attack_it.value().get<nlohmann::json::number_unsigned_t>();
		if (attack > std::numeric_limits<std::underlying_type_t<domain::AttackDefense>>::max())
		{
			fail(std::move(attack_path), std::format("must less than {}", std::numeric_limits<std::underlying_type_t<domain::AttackDefense>>::max()));
			return std::nullopt;
		}

		const auto defense_it = monster.value().find("defense");
		if (defense_it != monster.value().end() && !defense_it.value().is_number_unsigned())
		{
			fail(std::move(defense_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto defense = defense_it != monster.value().end() ? defense_it.value().get<nlohmann::json::number_unsigned_t>() : 0;
		if (defense > std::numeric_limits<std::underlying_type_t<domain::AttackDefense>>::max())
		{
			fail(std::move(defense_path), std::format("must less than {}", std::numeric_limits<std::underlying_type_t<domain::AttackDefense>>::max()));
			return std::nullopt;
		}

		std::optional<dsl::CardIdentity::Monster::PendulumScale> pendulum_scale;
		if (const auto it = monster.value().find("pendulum");
			it != monster.value().end())
		{
			pendulum_scale = read_identity_monster_pendulum(it, pendulum_scale_path);
			if (!pendulum_scale.has_value())
			{
				return std::nullopt;
			}
		}

		std::optional<utility::EnumMask<domain::LinkMarker>> link_marker;
		if (const auto it = monster.value().find("link_marker");
			it != monster.value().end())
		{
			link_marker = read_identity_monster_link_marker(it, link_marker_path);
			if (!link_marker.has_value())
			{
				return std::nullopt;
			}
		}

		// 怪兽不能带魔法/陷阱专属标签
		if (!reject_tags(out_subtypes, monster_forbidden_tags, tags_path))
		{
			return std::nullopt;
		}

		// NORMAL(通常怪兽)与EFFECT(效果怪兽)互斥
		if (!reject_multiple_tags(out_subtypes, {domain::CardSubtype::NORMAL, domain::CardSubtype::EFFECT}, tags_path))
		{
			return std::nullopt;
		}

		// 灵摆与连接互斥
		const auto has_pendulum_tag = out_subtypes.contains(domain::CardSubtype::PENDULUM);
		const auto has_link_tag = out_subtypes.contains(domain::CardSubtype::LINK);

		if (has_pendulum_tag && has_link_tag)
		{
			fail(std::move(tags_path), "`PENDULUM` and `LINK` tags are mutually exclusive");
			return std::nullopt;
		}

		if (pendulum_scale.has_value() && link_marker.has_value())
		{
			fail(std::move(monster_path), "`pendulum` and `link_marker` are mutually exclusive");
			return std::nullopt;
		}

		// 有标签必须有事实
		if (has_pendulum_tag && !pendulum_scale.has_value())
		{
			fail(std::move(tags_path), "tag `PENDULUM` requires `pendulum` data");
			return std::nullopt;
		}
		// 有标签必须有事实
		if (has_link_tag && !link_marker.has_value())
		{
			fail(std::move(tags_path), "tag `LINK` requires `link_marker` data");
			return std::nullopt;
		}

		// 有事实自动补标签
		if (pendulum_scale.has_value())
		{
			out_subtypes.add_with(domain::CardSubtype::PENDULUM);
		}
		// 有事实自动补标签
		if (link_marker.has_value())
		{
			out_subtypes.add_with(domain::CardSubtype::LINK);
		}

		return dsl::CardIdentity::Monster
		{
				.attribute = *attribute,
				.race = *race,
				.level = static_cast<domain::LevelRank>(static_cast<std::underlying_type_t<domain::LevelRank>>(level)),
				.attack = static_cast<domain::AttackDefense>(static_cast<std::underlying_type_t<domain::AttackDefense>>(attack)),
				.defense = static_cast<domain::AttackDefense>(static_cast<std::underlying_type_t<domain::AttackDefense>>(defense)),
				.pendulum_scale = pendulum_scale,
				.link_marker = link_marker,
		};
	}

	auto CardReaderJson::read_identity_monster_pendulum(
		const nlohmann::json::const_iterator& pendulum,
		const std::string_view path
	) noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>
	{
		auto pendulum_path = std::format("{}.pendulum", path);

		if (!pendulum.value().is_object())
		{
			fail(std::move(pendulum_path), "must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(pendulum.value(), {"left", "right"}))
		{
			fail(std::move(pendulum_path), "pendulum allows only `left` / `right`");
			return std::nullopt;
		}

		const auto left_it = pendulum.value().find("left");
		if (left_it == pendulum.value().end() || !left_it.value().is_number_unsigned())
		{
			fail(std::move(pendulum_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto left = left_it.value().get<nlohmann::json::number_unsigned_t>();
		if (left > 13)
		{
			fail(std::move(pendulum_path), "scale out of range 0...13");
			return std::nullopt;
		}

		const auto right_it = pendulum.value().find("right");
		if (right_it == pendulum.value().end() || !right_it.value().is_number_unsigned())
		{
			fail(std::move(pendulum_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto right = right_it.value().get<nlohmann::json::number_unsigned_t>();
		if (right > 13)
		{
			fail(std::move(pendulum_path), "scale out of range 0...13");
			return std::nullopt;
		}

		return dsl::CardIdentity::Monster::PendulumScale
		{
				.left = static_cast<domain::PendulumScale>(static_cast<std::underlying_type_t<domain::PendulumScale>>(left)),
				.right = static_cast<domain::PendulumScale>(static_cast<std::underlying_type_t<domain::PendulumScale>>(right)),
		};
	}

	auto CardReaderJson::read_identity_monster_link_marker(
		const nlohmann::json::const_iterator& link_marker,
		const std::string_view path
	) noexcept -> std::optional<utility::EnumMask<domain::LinkMarker>>
	{
		auto link_marker_path = std::format("{}.link_marker", path);

		if (!link_marker.value().is_array())
		{
			fail(std::move(link_marker_path), "must be an array");
			return std::nullopt;
		}

		utility::EnumMask<domain::LinkMarker> markers{};
		for (const auto [index, item]: link_marker.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", link_marker_path, index);

			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto marker = utility::from_string<domain::LinkMarker>(text);
			if (!marker.has_value())
			{
				fail(std::move(item_path), std::format("unknown link marker `{}`", text));
				return std::nullopt;
			}

			markers.add_with(*marker);
		}

		return markers;
	}

	auto CardReaderJson::read_identity_spell(
		const nlohmann::json::const_iterator& spell,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Spell>
	{
		auto spell_path = std::format("{}.spell", path);

		const auto tags_path = std::format("{}.tags", spell_path);

		if (!spell.value().is_object())
		{
			fail(std::move(spell_path), "must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(spell.value(), {"tags"}))
		{
			fail(std::move(spell_path), "has unknown field");
			return std::nullopt;
		}

		if (const auto it = spell.value().find("tags");
			it != spell.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		// 魔法不能带怪兽/陷阱专属标签;类别标签互斥
		if (
			!reject_tags(out_subtypes, monster_only_tags, tags_path) ||
			!reject_tags(out_subtypes, trap_only_tags, tags_path) ||
			!reject_multiple_tags(out_subtypes, spell_exclusive_tags, tags_path)
		)
		{
			return std::nullopt;
		}

		return dsl::CardIdentity::Spell{};
	}

	auto CardReaderJson::read_identity_trap(
		const nlohmann::json::const_iterator& trap,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Trap>
	{
		auto trap_path = std::format("{}.trap", path);

		const auto tags_path = std::format("{}.tags", trap_path);

		if (!trap.value().is_object())
		{
			fail(std::move(trap_path), "must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(trap.value(), {"tags"}))
		{
			fail(std::move(trap_path), "has unknown field");
			return std::nullopt;
		}

		if (const auto it = trap.value().find("tags");
			it != trap.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		// 陷阱不能带怪兽/魔法专属标签;类别标签互斥
		if (
			!reject_tags(out_subtypes, monster_only_tags, tags_path) ||
			!reject_tags(out_subtypes, spell_only_tags, tags_path) ||
			!reject_tags(out_subtypes, trap_forbidden_tags, tags_path) ||
			!reject_multiple_tags(out_subtypes, trap_exclusive_tags, tags_path)
		)
		{
			return std::nullopt;
		}

		return dsl::CardIdentity::Trap{};
	}

	auto CardReaderJson::read_identity_subtypes(
		const nlohmann::json::const_iterator& subtypes,
		const std::string_view path
	) noexcept -> std::optional<utility::EnumMask<domain::CardSubtype>>
	{
		if (!subtypes.value().is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		utility::EnumMask<domain::CardSubtype> result{};
		for (const auto [index, item]: subtypes.value() | std::views::enumerate)
		{
			auto subtype_item_path = std::format("{}[{}]", path, index);

			if (!item.is_string())
			{
				fail(std::move(subtype_item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto subtype = utility::from_string<domain::CardSubtype>(text);
			if (!subtype.has_value())
			{
				fail(std::move(subtype_item_path), std::format("unknown subtype `{}`", text));
				return std::nullopt;
			}

			result.add_with(*subtype);
		}

		return result;
	}

	auto CardReaderJson::read_identity_archetypes(
		const nlohmann::json::const_iterator& archetypes,
		const std::string_view path
	) noexcept -> std::optional<std::vector<dsl::ArchetypeId>>
	{
		auto archetypes_path = std::format("{}.archetypes", path);

		if (!archetypes.value().is_array())
		{
			fail(std::move(archetypes_path), "must be an array");
			return std::nullopt;
		}

		std::vector<dsl::ArchetypeId> as{};
		as.reserve(archetypes.value().size());

		for (const auto [index, item]: archetypes.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", archetypes_path, index);

			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto archetype = ArchetypeRegistry::instance().id_of(text);

			as.push_back(archetype);
		}

		return as;
	}

	auto CardReaderJson::read_identity_code_list(
		const nlohmann::json::const_iterator& code_list,
		const std::string_view path
	) noexcept -> std::optional<std::vector<domain::CardCode>>
	{
		auto code_list_path = std::format("{}.code_list", path);

		if (!code_list.value().is_array())
		{
			fail(std::move(code_list_path), "must be an array");
			return std::nullopt;
		}

		std::vector<domain::CardCode> cl{};
		cl.reserve(code_list.value().size());

		for (const auto [index, item]: code_list.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", code_list_path, index);

			if (!item.is_number_unsigned())
			{
				fail(std::move(item_path), "must be an integer");
				return std::nullopt;
			}

			const auto code = item.get<nlohmann::json::number_unsigned_t>();
			if (code > std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max())
			{
				fail(std::move(item_path), std::format("must less than {}", std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max()));
				return std::nullopt;
			}

			cl.push_back(static_cast<domain::CardCode>(static_cast<std::underlying_type_t<domain::CardCode>>(code)));
		}

		return cl;
	}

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

		if (!only_specified_keys(json, {"method", "materials"}))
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!json.is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(json, {"card", "filter", "count"}))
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"method", "tuner", "non_tuner"}))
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"method", "material", "count"}))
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"method", "material", "count"}))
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool") && TypeRegistry::instance().contains("int"));

		if (!only_specified_keys(json, {"method", "material", "level"}))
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
		auto level = read_expression(level_it.value(), TypeRegistry::instance().find("int")->id, level_path);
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"method", "condition", "cost", "source_zones", "once_per_turn"}))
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

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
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

				if (auto c = read_statement_list(it.value(), dsl::Phase::COST, cost_path);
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool") && TypeRegistry::instance().contains("card"));

		return read_expression(json, TypeRegistry::instance().find("bool")->id, path);
	}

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

	auto CardReaderJson::read_activated_effect_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::ActivatedEffect>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "activated");
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"type", "activation", "zones", "condition", "cost", "target", "effect", "usage", "mutex", "properties"}))
		{
			fail(path, "activated effect allows only `type` / `activation` / `zones` / `condition` / `cost` / `target` / `effect` / `usage` / `mutex` / `properties`");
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

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
			if (!condition.has_value())
			{
				return std::nullopt;
			}
		}

		dsl::StatementList cost;
		dsl::StatementList target;
		dsl::StatementList effect;
		bool error = false;
		const auto do_read = [&](const std::string_view name, const dsl::Phase phase, dsl::StatementList& out) noexcept -> void
		{
			if (error)
			{
				return;
			}

			if (const auto it = json.find(name);
				it != json.end())
			{
				const auto name_path = std::format("{}.{}", path, name);

				if (auto list = read_statement_list(it.value(), phase, name_path);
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
		do_read("cost", dsl::Phase::COST, cost);
		do_read("target", dsl::Phase::TARGET, target);
		do_read("effect", dsl::Phase::RESOLVE, effect);
		scopes_.pop_back();

		if (error)
		{
			return std::nullopt;
		}

		return dsl::ActivatedEffect
		{
				.activation = *std::move(activation),
				.activation_zones = activation_zones,
				.condition = std::move(condition),
				.cost = std::move(cost),
				.target = std::move(target),
				.effect = std::move(effect),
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

		if (mode == "activation")
		{
			if (!only_specified_keys(activation.value(), {"mode", "source", "condition", "timing"}))
			{
				fail(path, "activation allows only `mode` / `source` / `condition` / `timing`");
				return std::nullopt;
			}

			if (const auto it = activation.value().find("source");
				it != activation.value().end())
			{
				auto spec = read_activated_effect_activation_trigger_spec(activation.value(), path);
				if (!spec.has_value())
				{
					return std::nullopt;
				}

				return dsl::ActivationKind{dsl::CardActivation{.timing = std::move(spec)}};
			}

			if (activation.value().contains("condition") || activation.value().contains("timing"))
			{
				fail(path, "`condition` / `timing` require `source`");
				return std::nullopt;
			}

			return dsl::ActivationKind{dsl::CardActivation{.timing = std::nullopt}};
		}

		if (mode == "ignition")
		{
			if (!only_specified_keys(activation.value(), {"mode"}))
			{
				fail(path, "ignition allows only `mode`");
				return std::nullopt;
			}

			return dsl::ActivationKind{dsl::Ignition{}};
		}

		if (mode == "trigger")
		{
			if (!only_specified_keys(activation.value(), {"mode", "source", "condition", "timing", "optional"}))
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
			if (!only_specified_keys(activation.value(), {"mode"}))
			{
				fail(path, "quick allows only `mode`");
				return std::nullopt;
			}

			return dsl::ActivationKind{dsl::Quick{}};
		}

		fail(std::move(mode_path), std::format("unknown activation mode `{}`", mode));
		return std::nullopt;
	}

	auto CardReaderJson::read_activated_effect_activation_trigger_spec(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::TriggerSpec>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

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

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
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

		if (!only_specified_keys(json, {"event", "phase", "battle_step", "damage_step"}))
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

	auto CardReaderJson::read_static_effect_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::StaticEffect>
	{
		LIBASSERT_DEBUG_ASSERT(json.is_object());
		LIBASSERT_DEBUG_ASSERT(json.contains("type") && json.at("type").is_string() && json.at("type").get_ref<const nlohmann::json::string_t&>() == "static");
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool") && TypeRegistry::instance().contains("card"));

		if (!only_specified_keys(json, {"type", "zones", "apply_to", "condition", "modifiers", "usage", "mutex", "properties"}))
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

		auto apply_to = read_expression(apply_to_it.value(), TypeRegistry::instance().find("bool")->id, apply_to_path);

		if (!apply_to.has_value())
		{
			return std::nullopt;
		}

		std::optional<dsl::Expression> condition;
		if (const auto it = json.find("condition");
			it != json.end())
		{
			const auto condition_path = std::format("{}.condition", path);

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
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
				.apply_to = {.element = TypeRegistry::instance().find("card")->id, .expression = *std::move(apply_to)},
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

		if (!only_specified_keys(json, {"call", "args"}))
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
		const auto* def = Vocabulary::instance().find(call);
		if (def == nullptr)
		{
			fail(std::move(call_path), std::format("unknown primitive `{}`", call));
			return std::nullopt;
		}

		if (def->kind != dsl::PrimitiveKind::STATIC)
		{
			fail(std::move(call_path), std::format("primitive `{}` is not a static modifier", def->name));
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"type", "condition", "cost", "source_zones", "usage", "mutex", "properties"}))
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

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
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

				if (auto c = read_statement_list(it.value(), dsl::Phase::COST, cost_path);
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
		LIBASSERT_DEBUG_ASSERT(TypeRegistry::instance().contains("bool"));

		if (!only_specified_keys(json, {"type", "condition", "tributes", "sources", "usage", "mutex", "properties"}))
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

			condition = read_expression(it.value(), TypeRegistry::instance().find("bool")->id, condition_path);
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

		if (!only_specified_keys(usage.value(), {"kind", "count", "verb"}))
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

	auto CardReaderJson::read_state_list(
		const nlohmann::json::const_iterator& states,
		const std::string_view path
	) noexcept -> std::optional<dsl::StateDeclarationList>
	{
		if (!states.value().is_object())
		{
			fail(path, "must be an object");
			return std::nullopt;
		}

		dsl::StateDeclarationList list{};
		list.reserve(states.value().size());

		for (const auto& [name, declaration]: states.value().items())
		{
			auto item_path = std::format("{}.{}", path, name);

			if (!declaration.is_object() || !only_specified_keys(declaration, {"lifetime", "scope"}))
			{
				fail(std::move(item_path), "allows only `lifetime` / `scope`");
				return std::nullopt;
			}

			const auto lifetime_it = declaration.find("lifetime");
			if (lifetime_it == declaration.end() || !lifetime_it.value().is_string())
			{
				fail(std::move(item_path), "missing `lifetime`");
				return std::nullopt;
			}

			const auto& lifetime_text = lifetime_it.value().get_ref<const nlohmann::json::string_t&>();
			const auto lifetime = utility::from_string<dsl::StateLifetime>(lifetime_text);
			if (!lifetime.has_value())
			{
				fail(std::move(item_path), std::format("unknown lifetime `{}`", lifetime_text));
				return std::nullopt;
			}

			auto scope = dsl::StateScope::CARD;
			if (const auto scope_it = declaration.find("scope");
				scope_it != declaration.end())
			{
				if (!scope_it.value().is_string())
				{
					fail(std::move(item_path), "`scope` must be a string");
					return std::nullopt;
				}

				const auto& scope_text = scope_it.value().get_ref<const nlohmann::json::string_t&>();
				const auto parsed_scope = utility::from_string<dsl::StateScope>(scope_text);
				if (!parsed_scope.has_value())
				{
					fail(std::move(item_path), std::format("unknown scope `{}`", scope_text));
					return std::nullopt;
				}

				scope = *parsed_scope;
			}

			// 玩家身上没有"离场/翻里侧/连锁"这些概念
			if (scope == dsl::StateScope::PLAYER && (*lifetime == dsl::StateLifetime::FACE_UP_ONLY || *lifetime == dsl::StateLifetime::UNTIL_CHAIN_END))
			{
				fail(std::move(item_path), "player state allows only UNTIL_END_OF_TURN / PERMANENT / MANUAL");
				return std::nullopt;
			}

			const dsl::StateDeclaration d{.lifetime = *lifetime, .scope = scope};
			if (const auto key = StateRegistry::instance().declare(name, d);
				!key.has_value())
			{
				// 同名但寿命不同:什么时候失效说不清,直接拒绝
				fail(std::move(item_path), "state name declared elsewhere with a different lifetime");
				return std::nullopt;
			}

			list.emplace_back(d);
		}

		return list;
	}

	CardReaderJson::CardReaderJson() noexcept
		: binding_id_{1}
	{
		// 根作用域
		scopes_.emplace_back();
	}

	auto CardReaderJson::instance() noexcept -> CardReaderJson&
	{
		// 解析器带状态(诊断/作用域栈/绑定计数),不能全局共享:
		// 别的线程可能正在解析另一张卡
		thread_local CardReaderJson instance{};

		return instance;
	}

	auto CardReaderJson::diagnostics() const noexcept -> const Diagnostics&
	{
		return diagnostics_;
	}

	auto CardReaderJson::take_diagnostics() noexcept -> Diagnostics
	{
		return std::exchange(diagnostics_, {});
	}

	auto CardReaderJson::read_card_script(const domain::CardCode code, const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::CardScript>
	{
		if (!json.is_object())
		{
			fail(path, "card script must be an object");
			return std::nullopt;
		}

		if (!only_specified_keys(json, {"identity", "summons", "effects", "states"}))
		{
			fail(path, "card script allows only `identity` / `summons` / `effects` / `states`");
			return std::nullopt;
		}

		auto identity = [&]() noexcept -> std::optional<dsl::CardIdentity>
		{
			auto identity_path = std::format("{}.identity", path);

			const auto it = json.find("identity");
			if (it == json.end())
			{
				fail(std::move(identity_path), "missing");
				return std::nullopt;
			}

			return read_identity(code, it, identity_path);
		}();

		if (!identity.has_value())
		{
			return std::nullopt;
		}

		dsl::SummonProcedureList summons;
		if (const auto it = json.find("summons");
			it != json.end())
		{
			const auto item_path = std::format("{}.summons", path);

			auto list = read_summon_list(it, item_path);
			if (!list.has_value())
			{
				return std::nullopt;
			}

			summons = *std::move(list);
		}

		dsl::StateDeclarationList states;
		if (const auto it = json.find("states");
			it != json.end())
		{
			const auto item_path = std::format("{}.states", path);

			auto list = read_state_list(it, item_path);
			if (!list.has_value())
			{
				return std::nullopt;
			}

			states = *std::move(list);
		}

		dsl::EffectList effects;
		if (const auto it = json.find("effects");
			it != json.end())
		{
			const auto item_path = std::format("{}.effects", path);

			auto list = read_effect_list(it, item_path);
			if (!list.has_value())
			{
				return std::nullopt;
			}

			effects = *std::move(list);
		}

		// ================================================================
		// 整卡校验:通常/效果 与 怪兽/魔法/陷阱 的关系
		// - 没效果的魔法/陷阱没有意义
		// - 有效果的怪兽不能带NORMAL(通常怪兽没有效果)
		// - 没有效果的怪兽一定带NORMAL(缺失时自动补上)
		// ================================================================

		const auto is_monster = std::holds_alternative<dsl::CardIdentity::Monster>(identity->kind);
		const auto has_effects = !effects.empty();

		if (!has_effects && !is_monster)
		{
			fail(path, "card without effects must be a monster");
			return std::nullopt;
		}

		if (is_monster && has_effects && identity->subtypes.contains(domain::CardSubtype::NORMAL))
		{
			fail(path, "monster with effects must not have `NORMAL` tag");
			return std::nullopt;
		}

		if (!has_effects && identity->subtypes.contains(domain::CardSubtype::EFFECT))
		{
			fail(path, "monster without effects must not have `EFFECT` tag");
			return std::nullopt;
		}

		// 怪兽的印刷标签:有效果 = EFFECT,没有效果 = NORMAL(缺哪个补哪个)
		if (is_monster)
		{
			identity->subtypes.add_with(has_effects ? domain::CardSubtype::EFFECT : domain::CardSubtype::NORMAL);
		}

		return dsl::CardScript{.identity = *std::move(identity), .summons = std::move(summons), .states = std::move(states), .effects = std::move(effects)};
	}
}
