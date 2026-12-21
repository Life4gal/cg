#pragma once

#include <optional>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/dsl/statement.hpp>
#include <cg/utility/enum.hpp>

namespace cg::dsl
{
	// 一个声明对应一个输入组
	// 选卡参数与 pick_cost 共用签名,绑定仅在本次手续内有效
	class ProcedureInput
	{
	public:
		BindingId binding;
		ExpressionList cards;

		[[nodiscard]] constexpr auto operator==(const ProcedureInput&) const -> bool = default;
	};

	class ProcedureInputList : public std::vector<ProcedureInput>
	{
	public:
		using vector::vector;
	};

	// 主动特召共用的只读条件、输入和执行段
	// 次数限制由所属手续或效果定义
	class SpecialSummonSpec
	{
	public:
		std::optional<Expression> condition;
		ProcedureInputList inputs;
		StatementList cost;
		utility::EnumMask<domain::Zone> source_zones;

		[[nodiscard]] constexpr auto operator==(const SpecialSummonSpec&) const -> bool = default;
	};
}
