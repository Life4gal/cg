#pragma once

#include <string>
#include <unordered_map>

#include <cg/dsl/archetype.hpp>

namespace cg::content
{
	class ArchetypeRegistry
	{
	public:
		using value_type = dsl::ArchetypeId::value_type;
		using entries_type = std::unordered_map<value_type, std::string>;

	private:
		entries_type entries_;

		ArchetypeRegistry() noexcept = default;

		// 仅内部移动
		ArchetypeRegistry(ArchetypeRegistry&&) noexcept = default;
		auto operator=(ArchetypeRegistry&&) noexcept -> ArchetypeRegistry& = default;

	public:
		// 不可复制
		ArchetypeRegistry(const ArchetypeRegistry&) noexcept = delete;
		auto operator=(const ArchetypeRegistry&) noexcept -> ArchetypeRegistry& = delete;

		~ArchetypeRegistry() noexcept = default;

		[[nodiscard]] static auto instance() noexcept -> ArchetypeRegistry&;

		[[nodiscard]] auto entries() const noexcept -> const entries_type&;

		[[nodiscard]] auto id_of(std::string_view text) noexcept -> dsl::ArchetypeId;

		[[nodiscard]] auto name_of(dsl::ArchetypeId id) noexcept -> std::string_view;
	};
}
