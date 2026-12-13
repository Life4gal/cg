#include <cg/content/state_registry.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto StateRegistry::instance() noexcept -> StateRegistry&
	{
		thread_local StateRegistry registry{};

		return registry;
	}

	auto StateRegistry::declare(std::string name, const dsl::StateDeclaration declaration) noexcept -> std::optional<dsl::StateKey>
	{
		if (const auto it = indices_.find(name);
			it != indices_.end())
		{
			LIBASSERT_DEBUG_ASSERT(it->second.raw() < states_.size());
			const auto& state = states_[it->second.raw()];

			// 同名必须是同一个寿命,否则"什么时候失效"就说不清了
			if (state.declaration.lifetime != declaration.lifetime)
			{
				return std::nullopt;
			}

			return it->second;
		}

		LIBASSERT_DEBUG_ASSERT(indices_.size() < max_count);
		LIBASSERT_DEBUG_ASSERT(indices_.size() == states_.size());

		const auto key = static_cast<dsl::StateKey::value_type>(indices_.size());
		const auto [it, inserted] = indices_.emplace(std::move(name), key);

		LIBASSERT_DEBUG_ASSERT(inserted);

		states_.emplace_back(it->first, declaration);

		return it->second;
	}

	auto StateRegistry::find(const std::string_view name) const noexcept -> dsl::StateKey
	{
		const auto it = indices_.find(name);
		if (it == indices_.end())
		{
			return dsl::StateKey{dsl::StateKey::invalid};
		}

		return it->second;
	}

	auto StateRegistry::name_of(const dsl::StateKey key) const noexcept -> std::string_view
	{
		LIBASSERT_DEBUG_ASSERT(key.valid() && key.raw() < states_.size());
		if (!key.valid() || key.raw() >= states_.size())
		{
			return {};
		}

		const auto& state = states_[key.raw()];
		return state.name;
	}

	auto StateRegistry::declaration_of(const dsl::StateKey key) const noexcept -> const dsl::StateDeclaration*
	{
		LIBASSERT_DEBUG_ASSERT(key.valid() && key.raw() < states_.size());
		if (!key.valid() || key.raw() >= states_.size())
		{
			return {};
		}

		const auto& state = states_[key.raw()];
		return &state.declaration;
	}
}
