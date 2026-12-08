#pragma once

#include <cg/utility/enum.hpp>

#include <cg/dsl/types.hpp>

namespace cg::content
{
	class TypeRegistry
	{
	public:
		using symbol_underlying_type = dsl::TypeDefinition::symbol_underlying_type;

		using symbol_resolver_type = dsl::TypeDefinition::symbol_resolver_type;
		using symbol_name_resolver_type = dsl::TypeDefinition::symbol_name_resolver_type;

		constexpr static dsl::TypeDefinition::SymbolResolver none_symbol_resolver{.symbol = nullptr, .symbol_name = nullptr};

		template<typename Symbol, typename SymbolName>
			requires(
				std::is_invocable_r_v<std::optional<symbol_underlying_type>, Symbol, std::string_view> &&
				std::is_invocable_r_v<std::string_view, SymbolName, symbol_underlying_type>
			)
		[[nodiscard]] static auto make_resolver(Symbol&& symbol_resolver, SymbolName&& symbol_name_resolver) noexcept -> dsl::TypeDefinition::SymbolResolver
		{
			return {.symbol = std::forward<Symbol>(symbol_resolver), .symbol_name = std::forward<SymbolName>(symbol_name_resolver)};
		}

		template<auto Symbol, auto SymbolName>
			requires requires
			{
				{ Symbol(std::string_view{}) } -> std::same_as<std::optional<symbol_underlying_type>>;
				{ SymbolName(symbol_underlying_type{}) } -> std::same_as<std::string_view>;
			}
		[[nodiscard]] static auto make_resolver() noexcept -> dsl::TypeDefinition::SymbolResolver
		{
			return TypeRegistry::make_resolver(Symbol, SymbolName);
		}

		template<typename EnumType>
			requires std::is_scoped_enum_v<EnumType>
		[[nodiscard]] static auto make_resolver() noexcept -> dsl::TypeDefinition::SymbolResolver
		{
			const auto symbol_resolver = [](const std::string_view name) noexcept -> std::optional<symbol_underlying_type>
			{
				// FIXME(OPT): 支持纠错,例如"enum"=>"ENUM"
				const auto symbol = utility::from_string<EnumType>(name);
				if (!symbol.has_value())
				{
					return std::nullopt;
				}

				return std::to_underlying(*symbol);
			};
			const auto symbol_name_resolver = [](const symbol_underlying_type symbol) noexcept -> std::string_view
			{
				const auto v = static_cast<std::underlying_type_t<EnumType>>(symbol);
				const auto e = static_cast<EnumType>(v);
				return utility::to_string(e);
			};

			return TypeRegistry::make_resolver(symbol_resolver, symbol_name_resolver);
		}

	private:
		dsl::TypeDefinitions definitions_;

		[[nodiscard]] auto generate_id() const noexcept -> dsl::TypeId;

		auto do_register(
			std::string_view name,
			dsl::ValueClass value_class,
			dsl::TypeDefinition::SymbolResolver symbol_resolver
		) noexcept -> void;
		auto do_register_all() noexcept -> void;

		TypeRegistry() noexcept = default;

		// 仅内部移动
		TypeRegistry(TypeRegistry&&) noexcept = default;
		auto operator=(TypeRegistry&&) noexcept -> TypeRegistry& = default;

	public:
		// 不可复制
		TypeRegistry(const TypeRegistry&) noexcept = delete;
		auto operator=(const TypeRegistry&) noexcept -> TypeRegistry& = delete;

		~TypeRegistry() noexcept = default;

		[[nodiscard]] static auto instance() noexcept -> const TypeRegistry&;

		[[nodiscard]] auto contains(dsl::TypeId id) const noexcept -> bool;
		[[nodiscard]] auto contains(std::string_view name) const noexcept -> bool;

		[[nodiscard]] auto find(dsl::TypeId id) const noexcept -> const dsl::TypeDefinition*;
		[[nodiscard]] auto find(std::string_view name) const noexcept -> const dsl::TypeDefinition*;
	};
}
