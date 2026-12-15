#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/dsl/expression.hpp>

namespace cg::dsl
{
	class Statement;

	class StatementList : public std::vector<Statement> {};

	enum class Conjunction : std::uint8_t
	{
		NONE,
		AND,
		AND_IF_YOU_DO,
		THEN,
		ALSO,
		ALSO_AFTER_THAT,
	};

	// 动作/选择类原语调用
	class ActionCall
	{
	public:
		Primitive primitive;
		// 仅动作可指定与此前处理的时序关系,分支内的首个动作也可承接外层处理
		Conjunction conjunction;
		// 位置参数
		ExpressionList args;
		// 有返回值者可绑定
		std::optional<BindingId> binding;

		[[nodiscard]] constexpr auto operator==(const ActionCall&) const -> bool = default;
	};

	// 前置条件:不满足 → 中止本效果剩余处理
	class Guard
	{
	public:
		Expression condition;

		[[nodiscard]] constexpr auto operator==(const Guard&) const -> bool = default;
	};

	// 条件分支(条件不满足 → 走else或跳过)
	class If
	{
	public:
		Expression condition;
		StatementList then_body;
		StatementList else_body;

		[[nodiscard]] constexpr auto operator==(const If&) const -> bool = default;
	};

	// 遍历组(for_each <group> as <binding> { ... })
	class ForEach
	{
	public:
		Expression group;
		BindingId binding;
		StatementList body;

		[[nodiscard]] constexpr auto operator==(const ForEach&) const -> bool = default;
	};

	class Statement : public std::variant<ActionCall, Guard, If, ForEach>
	{
	public:
		using variant::variant;
	};
}
