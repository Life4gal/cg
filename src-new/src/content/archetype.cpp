#include <cg/content/archetype.hpp>

#include <cg/utility/hash.hpp>

namespace cg::content
{
	namespace
	{
		[[nodiscard]] auto do_hash(const std::string_view text) noexcept -> ArchetypeRegistry::value_type
		{
			return utility::hash<std::string_view>::operator()(text);
		}
	}

	auto ArchetypeRegistry::instance() noexcept -> ArchetypeRegistry&
	{
		static ArchetypeRegistry instance{};

		return instance;
	}

	auto ArchetypeRegistry::entries() const noexcept -> const entries_type&
	{
		return entries_;
	}

	auto ArchetypeRegistry::id_of(const std::string_view text) noexcept -> dsl::ArchetypeId
	{
		const auto hash = do_hash(text);

		if (!entries_.contains(hash))
		{
			entries_.emplace(hash, std::string{text});
		}

		return dsl::ArchetypeId{hash};
	}

	auto ArchetypeRegistry::name_of(const dsl::ArchetypeId id) noexcept -> std::string_view
	{
		const auto it = entries_.find(id.raw());
		if (it == entries_.end())
		{
			return {};
		}

		return it->second;
	}
}
