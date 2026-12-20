#pragma once

#include <cg/flow/catalog_action.hpp>

namespace cg::flow
{
	// 由驱动为每局分配唯一标识
	// 序号在局内跨动作递增
	class DecisionId
	{
	public:
		using session_type = std::uint64_t;
		using sequence_type = std::uint64_t;

		session_type session;
		sequence_type sequence;

		[[nodiscard]] auto operator==(const DecisionId&) const noexcept -> bool = default;
	};

	// 主动操作按局和空闲轮次定位,下标仅在该类别的可用候选中有效
	class CatalogId
	{
	public:
		using session_type = DecisionId::session_type;
		using revision_type = std::uint64_t;

		session_type session;
		revision_type revision;
		CatalogAction action;

		[[nodiscard]] constexpr auto operator==(const CatalogId&) const noexcept -> bool = default;
	};
}
