#pragma once

#include <limits>

#include <cg/domain/card.hpp>

namespace cg::dsl
{
	// 效果引用
	class EffectRef
	{
	public:
		// 效果数量不会超过255个
		using index_type = std::uint8_t;

		constexpr static auto max_count = std::numeric_limits<index_type>::max();

		// 效果所属的卡牌
		domain::CardCode code;
		// 该卡牌的哪一个效果
		index_type index;

		[[nodiscard]] constexpr auto operator==(const EffectRef&) const noexcept -> bool = default;
	};
}
