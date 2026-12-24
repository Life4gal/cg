#pragma once

#include <cg/execution/decision_driver.hpp>
#include <cg/execution/event.hpp>
#include <cg/execution/summon/synchro_summon_rules.hpp>

#include <cg/flow/rejection.hpp>
#include <cg/flow/duel_action.hpp>
#include <cg/flow/summon/summon_plan.hpp>

namespace cg::execution
{
	class EffectExecutor;
}

namespace cg::flow
{
	// 主动提交直接检查一组素材,效果后同调先选额外实例,再按执行时的场面选材
	class SynchroSummonProcedure
	{
	public:
		//

	private:
		static auto order_materials(state::reference_slots_type& materials) noexcept -> void;

		// 空组表示已无法同调,非法答复独立报告执行错误
		[[nodiscard]] static auto select_materials(
			const execution::SynchroSummonRules& rules,
			const execution::DecisionDriver& decisions,
			const SynchroSummonPlan::Choice& choice
		) noexcept -> execution::Task<result_type<state::reference_slots_type>>;

		// 两条入口共用的同批送墓
		static auto send_materials(state::State& state, const state::reference_slots_type& materials, execution::PendingEventList& events) noexcept -> void;

	public:
		// 主动手续
		[[nodiscard]] static auto prepare(
			state::reference_slot_type source,
			const SpecialSummonAction& action,
			SpecialSummonAction::synchro_materials_type& selection,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor
		) noexcept -> result_type<SynchroSummonPlan>;

		// 本环选择额外实例,实际执行时再重查关联与可选素材
		[[nodiscard]] static auto choose_target(
			const execution::SynchroSummonRules& rules,
			const execution::DecisionDriver& decisions,
			domain::Player player,
			const state::CardRelation& required
		) noexcept -> execution::Task<std::optional<SynchroSummonPlan>>;

		[[nodiscard]] static auto place(
			SynchroSummonPlan& plan,
			state::State& state,
			const execution::EffectExecutor& executor,
			const execution::DecisionDriver& decisions,
			execution::PendingEventList& events
		) noexcept -> execution::Task<result_type<SummonPlacement>>;
	};
}
