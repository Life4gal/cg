#include <cg/content/card_reader_json.hpp>

#include <format>
#include <ranges>

#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto CardReaderJson::contains_binding(const std::string_view name) const noexcept -> bool
	{
		return std::ranges::any_of(
			scopes_ | std::views::reverse,
			[name](const scope_type& scope) noexcept -> bool
			{
				return scope.contains(name);
			}
		);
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

	auto CardReaderJson::declare_binding(const nlohmann::json& name, const std::string_view path) noexcept -> std::optional<dsl::BindingId>
	{
		if (!name.is_string())
		{
			fail(path, "must be a string");
			return std::nullopt;
		}

		const auto& text = name.get_ref<const nlohmann::json::string_t&>();
		if (contains_binding(text))
		{
			fail(path, std::format("duplicate bind `{}` (shadowing forbidden)", text));
			return std::nullopt;
		}

		const auto id = generate_binding_id();
		scopes_.back().emplace(text, id);
		return id;
	}

	auto CardReaderJson::read_statement_list(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::StatementList>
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

			auto statement = read_statement(item, item_path);
			if (!statement.has_value())
			{
				return std::nullopt;
			}

			list.push_back(*std::move(statement));
		}

		return list;
	}

	auto CardReaderJson::read_statement(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Statement>
	{
		if (!json.is_object())
		{
			fail(path, "statement must be an object");
			return std::nullopt;
		}

		if (json.contains("call"))
		{
			auto body = read_call_statement_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{*std::move(body)};
		}

		if (json.contains("guard"))
		{
			auto body = read_guard_statement_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{*std::move(body)};
		}

		if (json.contains("if"))
		{
			auto body = read_if_statement_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{*std::move(body)};
		}

		if (json.contains("foreach"))
		{
			auto body = read_foreach_statement_body(json, path);
			if (!body.has_value())
			{
				return std::nullopt;
			}

			return dsl::Statement{*std::move(body)};
		}

		fail(path, "unknown statement form");
		return std::nullopt;
	}

	auto CardReaderJson::read_call_statement_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::ActionCall>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("call"));
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("void"));

		if (!json::only_specified_keys(json, {"call", "conjunction", "args", "bind"}))
		{
			fail(path, "call statement allows only `call` / `conjunction` / `args` / `bind`");
			return std::nullopt;
		}

		auto conjunction = dsl::Conjunction::NONE;
		if (const auto it = json.find("conjunction");
			it != json.end())
		{
			const auto parsed = read_call_statement_conjunction(it, path);
			if (!parsed.has_value())
			{
				return std::nullopt;
			}

			conjunction = *parsed;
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

		std::optional<dsl::BindingId> binding;
		if (const auto it = json.find("bind");
			it != json.end())
		{
			binding = declare_binding(it.value(), std::format("{}.bind", path));
			if (!binding)
			{
				return std::nullopt;
			}
		}

		return dsl::ActionCall{.primitive = def->primitive, .conjunction = conjunction, .args = *std::move(args), .binding = binding};
	}

	auto CardReaderJson::read_call_statement_conjunction(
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

	auto CardReaderJson::read_guard_statement_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::Guard>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("guard"));
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"guard"}))
		{
			fail(path, "guard allows only `guard`");
			return std::nullopt;
		}

		const auto guard_path = std::format("{}.guard", path);

		const auto guard_it = json.find("guard");
		auto condition = read_expression(guard_it.value(), types_.get().find("bool")->id, guard_path);
		if (!condition.has_value())
		{
			return std::nullopt;
		}

		return dsl::Guard{.condition = *std::move(condition)};
	}

	auto CardReaderJson::read_if_statement_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::If>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("if"));
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("bool"));

		if (!json::only_specified_keys(json, {"if", "then", "else"}))
		{
			fail(path, "if allows only `if` / `then` / `else`");
			return std::nullopt;
		}

		const auto if_path = std::format("{}.if", path);

		const auto if_it = json.find("if");
		auto condition = read_expression(if_it.value(), types_.get().find("bool")->id, if_path);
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
			auto list = read_statement_list(it.value(), then_path);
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
			auto list = read_statement_list(it.value(), else_path);
			scopes_.pop_back();

			if (!list.has_value())
			{
				return std::nullopt;
			}

			else_body = *std::move(list);
		}

		return dsl::If{.condition = *std::move(condition), .then_body = std::move(then_body), .else_body = std::move(else_body)};
	}

	auto CardReaderJson::read_foreach_statement_body(const nlohmann::json& json, const std::string_view path) noexcept -> std::optional<dsl::ForEach>
	{
		LIBASSERT_DEBUG_ASSERT(json.contains("foreach"));
		LIBASSERT_DEBUG_ASSERT(types_.get().contains("group"));

		if (!json::only_specified_keys(json, {"foreach", "as", "do"}))
		{
			fail(path, "foreach allows only `foreach` / `as` / `do`");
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

		auto group = read_expression(foreach_it.value(), types_.get().find("group")->id, foreach_path);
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

			auto list = read_statement_list(do_it.value(), do_path);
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
}
