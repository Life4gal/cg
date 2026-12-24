#pragma once

#include <optional>

#include <cg/execution/action.hpp>
#include <cg/execution/event.hpp>

#include <cg/flow/rejection.hpp>
#include <cg/flow/summon/summon_plan.hpp>

namespace cg
{
	namespace state
	{
		class State;
	}

	namespace execution
	{
		class CardStateResolver;
		class DecisionDriver;
	}
}

namespace cg::flow
{
	// 只借用本次手续需要的对象
	// 回合次数由Duel持有,连锁调度和宣言响应由Duel处理
	class NormalSummonProcedure
	{
	public:
		//

	private:
		std::reference_wrapper<state::State> state_;
		std::reference_wrapper<const execution::CardStateResolver> resolver_;
		std::reference_wrapper<const execution::DecisionDriver> decisions_;

		// 无法完成手续时返回空值,免解放时返回空列表
		[[nodiscard]] auto select_tributes(const NormalSummonPlan& plan) const noexcept -> execution::Task<std::optional<state::reference_slots_type>>;

	public:
		NormalSummonProcedure(state::State& state, const execution::CardStateResolver& resolver, const execution::DecisionDriver& decisions) noexcept;

		[[nodiscard]] auto choose_target(const execution::AdditionalNormalSummonRequestAction& request) const noexcept -> execution::Task<std::optional<NormalSummonPlan>>;

		// 占用通召权的手续在解放前消耗次数,召唤无效也不返还
		[[nodiscard]] auto place(NormalSummonPlan& plan, bool& normal_summoned, execution::PendingEventList& events) const noexcept -> execution::Task<result_type<SummonPlacement>>;
	};
}
