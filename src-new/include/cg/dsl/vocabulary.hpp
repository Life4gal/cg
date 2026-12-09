#pragma once

#include <string>
#include <vector>
#include <variant>

#include <cg/dsl/types.hpp>

#include <cg/utility/enum.hpp>

namespace cg::dsl
{
	// 词汇表原语ID
	class PrimitiveId : public utility::Opacity<class TagPrimitive, std::uint32_t, std::numeric_limits<std::uint32_t>::max()>
	{
	public:
		using Opacity::Opacity;
	};

	enum class Phase : std::uint8_t
	{
		// 检查是否满足条件
		REQUIRE,
		// 支付代价
		COST,
		// 选择对象
		TARGET,
		// 解析/处理
		RESOLVE,
		// 静态修饰符(非连锁段)
		STATIC,
	};

	enum class PrimitiveKind : std::uint8_t
	{
		// 条件过滤 -- 如检查属性/种族
		PREDICATE,
		// 查询状态 -- 如查询当前攻击力
		QUERY,
		// 选择 -- 如选择一个区域,选择一张卡牌
		SELECT,
		// 行为 -- 如进行特殊召唤
		ACTION,
		// 控制 -- 执行类控制原语(If/ForEach/Guard/连词为语法,不占此类)
		CONTROL,
		// 静态修饰符(非连锁段)
		STATIC,
	};

	class ParamDefinition
	{
	public:
		// 普通值参数:一个表达式
		class Value
		{
		public:
			TypeId type;

			[[nodiscard]] constexpr auto operator==(const Value&) const -> bool = default;
		};

		// 作用域参数:表达式在一个 scoped 元素的作用域内求值
		// - element = 当前元素的类型;表达式内用 `$` 原语读取
		// - type    = 表达式类型(过滤/条件 = bool;投影/映射 = 任意结果类型)
		class Scoped
		{
		public:
			TypeId element;
			TypeId type;

			[[nodiscard]] constexpr auto operator==(const Scoped&) const -> bool = default;
		};

		// 参数形态
		class Kind : public std::variant<Value, Scoped> {};

		// 参数名(仅诊断/生成视图;调用处为位置参数)
		std::string name;
		// 参数形态(普通值/作用域内求值)
		Kind kind;
		// 是否必须提供
		bool required;

		[[nodiscard]] constexpr auto operator==(const ParamDefinition&) const -> bool = default;
	};

	class PrimitiveDefinition
	{
	public:
		PrimitiveId id;
		// 规范名(表示层按此名解析;如"destroy")
		std::string name;
		// 类型
		PrimitiveKind kind;
		// 是否改变状态
		bool mutating;
		// 允许出现的阶段
		utility::EnumMask<Phase> phases;
		// 参数定义
		std::vector<ParamDefinition> params;
		// 返回值类型(无返回值 = ValueClass::VOID类型id)
		TypeId returns;

		// 说明(自由文本)
		std::string doc;

		[[nodiscard]] constexpr auto operator==(const PrimitiveDefinition&) const -> bool = default;
	};

	class PrimitiveDefinitions : public std::vector<PrimitiveDefinition>
	{
	public:
		using vector::vector;
	};
}
