#pragma once

#include <cg/dsl/summon_procedure.hpp>

#include <cg/execution/summon/extra_summon_rules.hpp>
#include <cg/execution/summon/link.hpp>

namespace cg::execution
{
	class Interpreter;

	class LinkSummonRules
	{
	public:
		[[nodiscard]] static auto collect_field(const state::State& state, domain::Player player, const CardStateResolver& resolver) noexcept -> LinkField;

		// 投影给玩家时筛选全场己方候选,校验提交时只筛选请求中的实例
		// 保留输入顺序和重复项,由 LinkRequirement::accepts 拒绝重复选材
		[[nodiscard]] static auto build_requirement(
			state::reference_slot_type source,
			const dsl::LinkProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const CardStateResolver& resolver,
			const Interpreter& interpreter
		) noexcept -> LinkRequirement;
	};
}
