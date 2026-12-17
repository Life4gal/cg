#pragma once

#include <cg/flow/catalog.hpp>

namespace cg::flow
{
	// 由驱动为每局分配唯一标识
	// 序号在局内跨动作递增
	class DecisionId
	{
	public:
		std::uint64_t session;
		std::uint64_t sequence;

		[[nodiscard]] auto operator==(const DecisionId&) const noexcept -> bool = default;
	};

	// 主动操作按局和空闲轮次定位,下标仅在该类别的可用候选中有效
	class CatalogId
	{
	public:
		std::uint64_t session;
		std::uint64_t revision;
		CatalogAction action;

		[[nodiscard]] constexpr auto operator==(const CatalogId&) const noexcept -> bool = default;
	};
}
