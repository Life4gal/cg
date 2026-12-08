#pragma once

#include <array>
#include <string_view>

namespace cg::dsl
{
	// BooleanOperator
	constexpr std::array<std::string_view, 3> boolean_operator_names
	{
			"and",
			"or",
			"not",
	};

	// CompareOperator
	constexpr std::array<std::string_view, 6> compare_operator_names
	{
			"eq",
			"ne",
			"lt",
			"le",
			"gt",
			"ge",
	};

	// ArithmeticOperator
	constexpr std::array<std::string_view, 6> arithmetic_operator_names
	{
			"add",
			"sub",
			"mul",
			"div",
			"min",
			"max",
	};
}
