#pragma once

#include <unordered_map>

#include <cg/dsl/state.hpp>

namespace cg::content
{
	// 仅合并当前卡集的声明
	// 定义由卡集持有,同名同义的声明允许共享
	class StateRegistry
	{
	public:
		using states_type = std::unordered_map<dsl::StateKey::value_type, dsl::StateDeclaration>;

	private:
		states_type states_;

	public:
		[[nodiscard]] auto declare(const dsl::StateDeclaration& declaration) noexcept -> bool;
		[[nodiscard]] auto declaration_of(dsl::StateKey key) const noexcept -> const dsl::StateDeclaration*;
	};
}
