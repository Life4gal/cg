#pragma once

#include <limits>

#include <cg/utility/opacity.hpp>

namespace cg::dsl
{
	// 系列/字段ID
	// FNV-1a 64位哈希值 => hash("字段名称")
	class ArchetypeId : public utility::Opacity<class TagArchetype, std::uint64_t, std::numeric_limits<std::uint64_t>::max()>
	{
	public:
		using Opacity::Opacity;
	};
}
