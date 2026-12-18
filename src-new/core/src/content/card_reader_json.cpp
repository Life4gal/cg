#include <cg/content/card_reader_json.hpp>

#include <format>

#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

namespace cg::content
{
	auto CardReaderJson::fail(std::string path, std::string message) noexcept -> void
	{
		diagnostics_.emplace_back(std::move(path), std::move(message));
	}

	auto CardReaderJson::fail(const std::string_view path, std::string message) noexcept -> void
	{
		fail(std::string{path}, std::move(message));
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

			if (!declaration.is_object() || !json::only_specified_keys(declaration, {"lifetime", "scope"}))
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

			list.emplace_back(name, *lifetime, scope);
		}

		return list;
	}

	CardReaderJson::CardReaderJson(const Vocabulary& vocabulary) noexcept
		: vocabulary_{vocabulary},
		  types_{vocabulary.types()},
		  binding_id_{1}
	{
		// 根作用域
		scopes_.emplace_back();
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
		binding_id_ = 1;
		if (!json.is_object())
		{
			fail(path, "card script must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(json, {"identity", "summons", "effects", "states"}))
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

		dsl::CardScript script{.identity = *std::move(identity), .summons = std::move(summons), .states = std::move(states), .effects = std::move(effects)};
		if (auto error = validate_script(vocabulary_, script, path))
		{
			diagnostics_.push_back(*std::move(error));
			return std::nullopt;
		}

		return script;
	}
}
