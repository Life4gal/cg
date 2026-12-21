#pragma once

#include <cstdint>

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

	// 主动操作只绑定本局的空闲轮次,动作本身携带完整参数
	class ActionId
	{
	public:
		using session_type = DecisionId::session_type;
		using revision_type = std::uint64_t;

		session_type session;
		revision_type revision;

		[[nodiscard]] constexpr auto operator==(const ActionId&) const noexcept -> bool = default;
	};
}
