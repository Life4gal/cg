#pragma once

#include <vector>

#include <cg/execution/normal_summon_requirement.hpp>

#include <cg/flow/input_id.hpp>

namespace cg::flow
{
	// 仅供当前有主动权的席位使用,位置与同一份PlayerView对应
	class ActionContext
	{
	public:
		CatalogId::session_type session;
		CatalogId::revision_type revision;

		// 本回合尚有通常召唤次数,能否进行还取决于阶段和场面
		bool normal_summon_remaining;
		// 主要阶段且有次数时按本席手牌下标排列,无资格的卡对应空列表
		std::vector<execution::NormalSummonRequirementList> normal_summons;

		[[nodiscard]] constexpr auto operator==(const ActionContext&) const noexcept -> bool = default;
	};
}
