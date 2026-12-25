#pragma once

#include <cg/flow/summon/special_summon_procedure.hpp>

#include <cg/execution/decision_driver.hpp>
#include <cg/execution/summon/xyz_summon_rules.hpp>

namespace cg::flow
{
	class XyzSummonProcedure
	{
	public:
		// 按当前局面复核提交,通过后将selection改写为按原格排序的重放输入,此时尚未移动卡片
		[[nodiscard]] static auto prepare(
			state::reference_slot_type source,
			const SpecialSummonAction& action,
			SpecialSummonAction::xyz_materials_type& selection,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor
		) noexcept -> result_type<XyzSummonPlan>;

		[[nodiscard]] static auto choose_target(
			const execution::XyzSummonRules& rules,
			const execution::DecisionDriver& decisions,
			domain::Player player
		) noexcept -> execution::Task<std::optional<XyzSummonPlan>>;

		// 先附着素材腾出格位,再放置目标,召唤是否成立由共用的宣言和响应流程决定
		[[nodiscard]] static auto place(
			XyzSummonPlan& plan,
			state::State& state,
			const execution::EffectExecutor& executor,
			const execution::DecisionDriver& decisions
		) noexcept -> execution::Task<result_type<SummonPlacement>>;
	};
}
