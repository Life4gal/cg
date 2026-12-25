#pragma once

#include <cg/execution/event.hpp>

#include <cg/flow/rejection.hpp>
#include <cg/flow/duel_action.hpp>
#include <cg/flow/summon/summon_plan.hpp>

namespace cg::execution
{
	class DecisionDriver;
	class EffectExecutor;
}

namespace cg::state
{
	class State;
}

namespace cg::dsl
{
	class CardScript;
}

namespace cg::flow
{
	// 脚本手续校验与支付,不解释额外卡组的素材规则
	class SpecialSummonProcedure
	{
	public:
		// 本席投影与主动提交共用脚本路线的限次检查,返回成功后是否需要登记
		[[nodiscard]] static auto check_script_limit(
			const dsl::CardScript& script,
			const dsl::SpecialSummonRoute& route,
			state::reference_slot_type source,
			const state::State& state
		) noexcept -> result_type<bool>;

		[[nodiscard]] static auto prepare(
			state::reference_slot_type source,
			const SpecialSummonAction& action,
			const SpecialSummonAction::input_type& parameters,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor
		) noexcept -> result_type<ScriptSpecialSummonPlan>;

		[[nodiscard]] static auto place(
			ScriptSpecialSummonPlan& plan,
			state::State& state,
			const execution::EffectExecutor& executor,
			execution::PendingEventList& events
		) noexcept -> execution::Task<result_type<SummonPlacement>>;

		// 同调和连接先将直接素材同批送墓,再进入放置时点
		static auto send_materials(state::State& state, const state::reference_slots_type& materials, domain::Reason reason, execution::PendingEventList& events) noexcept -> void;

		// 效果后同调和超量均在素材离场后按实际空位选择落点与表侧表示
		[[nodiscard]] static auto choose_extra_placement(
			const state::State& state,
			state::reference_slot_type card,
			const execution::DecisionDriver& decisions
		) noexcept -> execution::Task<result_type<domain::AnyMonsterPlacement>>;

		// 各类特召支付或处理素材后共用,只移动到已选落点,返回实际出场前的位置
		[[nodiscard]] static auto place_monster(state::State& state, state::reference_slot_type card, const domain::AnyMonsterPlacement& placement) noexcept -> domain::Placement;
	};
}
