#pragma once

#include <map>
#include <vector>

#include <cg/dsl/expression.hpp>

#include <cg/execution/value.hpp>

#include <cg/state/slot.hpp>

namespace cg::execution
{
	// 仅在选定对象到本环开始处理之间保存关联周期,DSL读取的值仍为Group
	class Targets
	{
	public:
		using value_type = std::vector<state::CardRelation>;

	private:
		value_type cards_;

	public:
		explicit Targets(const Group& cards) noexcept;

		[[nodiscard]] auto related() const noexcept -> Group;
	};

	// 结算检索的绑定保留各实例的查看权限,作为普通组读取时仍包含已移动的卡
	class DeckSelection
	{
	public:
		using value_type = std::vector<Card>;

	private:
		value_type cards_;

	public:
		DeckSelection(const Group& selected, domain::Player viewer) noexcept;

		[[nodiscard]] auto cards() const noexcept -> const value_type&;
		[[nodiscard]] auto group() const noexcept -> Group;
	};

	// 带关联的组只在绑定中保存,表达式读取时还原为脚本值
	class Binding : public std::variant<Value, Targets, DeckSelection>
	{
	public:
		using variant::variant;

		[[nodiscard]] auto value() const noexcept -> Value;
	};

	// 效果帧的求值状态(绑定/元素作用域)
	class Frame
	{
	public:
		using bindings_type = std::map<dsl::BindingId, Binding>;
		using scopes_type = state::reference_slots_type;

		bindings_type bindings;
		// 元素作用域栈,$原语读取最内层元素
		scopes_type element_scopes;

		[[nodiscard]] auto find(dsl::BindingId id) const noexcept -> const Binding*;
		// 仅匹配直接引用绑定的表达式
		[[nodiscard]] auto find(const dsl::Expression& expression) const noexcept -> const Binding*;

		auto resolve_targets() noexcept -> void;
	};
}
