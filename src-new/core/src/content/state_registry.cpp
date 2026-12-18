#include <cg/content/state_registry.hpp>

namespace cg::content
{
	auto StateRegistry::declare(const dsl::StateDeclaration& declaration) noexcept -> bool
	{
		const auto key = declaration.key();
		if (!key.valid())
		{
			return false;
		}

		// 比较完整声明,不同名字即使散列相同也不能共用一个键
		const auto [it, inserted] = states_.try_emplace(key.raw(), declaration);
		return inserted || it->second == declaration;
	}

	auto StateRegistry::declaration_of(const dsl::StateKey key) const noexcept -> const dsl::StateDeclaration*
	{
		const auto it = states_.find(key.raw());
		if (it == states_.end())
		{
			return nullptr;
		}

		return &it->second;
	}
}
