#pragma once

#include <vector>
#include <limits>
#include <string_view>
#include <optional>

#include <cg/utility/opacity.hpp>

namespace cg::dsl
{
	// 词汇表类型ID
	class TypeId : public utility::Opacity<class TagType, std::uint32_t, std::numeric_limits<std::uint32_t>::max()>
	{
	public:
		using Opacity::Opacity;
	};

	// 值类别
	enum class ValueClass : std::uint8_t
	{
		// ====================
		// 基础类别
		// ====================
		VOID,
		BOOL,
		INT,
		CARD,
		GROUP,

		// ====================
		// 开放名域(如系列/字段名)
		// ====================
		SYMBOL,

		// ====================
		// 枚举值(domain中的定义)
		// ====================
		ENUM,
		ENUM_SET,
	};

	class TypeDefinition
	{
	public:
		using symbol_underlying_type = std::uint64_t;

		using symbol_resolver_type = auto (*)(std::string_view name) noexcept -> std::optional<symbol_underlying_type>;
		using symbol_name_resolver_type = auto (*)(symbol_underlying_type symbol) noexcept -> std::string_view;

		class SymbolResolver
		{
		public:
			symbol_resolver_type symbol;
			symbol_name_resolver_type symbol_name;
		};

		TypeId id;
		std::string_view name;
		ValueClass value_class;
		SymbolResolver symbol_resolver;
	};

	class TypeDefinitions : public std::vector<TypeDefinition>
	{
	public:
		using vector::vector;
	};
}
