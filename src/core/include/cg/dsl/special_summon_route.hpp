#pragma once

#include <variant>

#include <cg/dsl/effect_ref.hpp>

namespace cg::dsl
{
	// 卡片定义中的召唤手续,下标对应 CardScript::summons
	class SummonProcedureRef
	{
	public:
		using index_type = std::size_t;

		domain::CardCode code;
		index_type index;

		[[nodiscard]] constexpr auto operator==(const SummonProcedureRef&) const noexcept -> bool = default;
	};

	// 效果外手续和未分类效果分别使用各自的定义下标,与菜单顺序、限次归属独立
	class SpecialSummonRoute : public std::variant<SummonProcedureRef, EffectRef>
	{
	public:
		using variant::variant;
	};
}
