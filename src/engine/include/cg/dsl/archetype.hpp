#pragma once

#include <limits>
#include <string_view>

#include <cg/utility/hash.hpp>
#include <cg/utility/opacity.hpp>

namespace cg::dsl
{
	// 系列/字段ID
	// FNV-1a 64位哈希值 => hash("字段名称")
	class ArchetypeId : public utility::Opacity<class TagArchetype, std::uint64_t, std::numeric_limits<std::uint64_t>::max()>
	{
	public:
		using Opacity::Opacity;

		[[nodiscard]] constexpr static auto of(const std::string_view name) noexcept -> ArchetypeId
		{
			return ArchetypeId{utility::fnv1a_64(name)};
		}
	};
}
