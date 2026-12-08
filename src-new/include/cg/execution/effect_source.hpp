#pragma once

#include <cg/state/slot.hpp>

#include <cg/dsl/effect_ref.hpp>

namespace cg::execution
{
	// 效果来源:卡牌实例 + 该实例的第几个效果
	// - 与 dsl::EffectRef(卡密 + 效果序号)相对:后者是内容侧的引用,不随决斗变化
	class EffectSource
	{
	public:
		using index_type = dsl::EffectRef::index_type;

		// 效果所属卡牌实例
		state::reference_slot_type card;
		// 该卡牌的哪一个效果
		index_type index;
	};
}
