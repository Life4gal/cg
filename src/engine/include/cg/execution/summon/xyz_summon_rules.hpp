#pragma once

#include <cg/dsl/summon_procedure.hpp>

#include <cg/execution/summon/extra_summon_rules.hpp>
#include <cg/execution/summon/xyz.hpp>

namespace cg::execution
{
	class Interpreter;

	class XyzSummonRules
	{
	public:
		// 投影给玩家时筛选全场己方候选,校验提交时只筛选请求中的实例
		// 保留输入顺序和重复项,由 XyzRequirement::accepts 拒绝重复选材
		[[nodiscard]] static auto build_requirement(
			state::reference_slot_type source,
			const dsl::XyzProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const CardStateResolver& resolver,
			const Interpreter& interpreter
		) noexcept -> XyzRequirement;
	};
}
