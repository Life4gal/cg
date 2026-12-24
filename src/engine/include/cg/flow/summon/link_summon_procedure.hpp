#pragma once

#include <cg/flow/summon/special_summon_procedure.hpp>

namespace cg::flow
{
	class LinkSummonProcedure
	{
	public:
		// 按当前局面复核提交,通过后将selection改写为按原格排序的重放输入,此时尚未移动卡片
		[[nodiscard]] static auto prepare(
			state::reference_slot_type source,
			const SpecialSummonAction& action,
			SpecialSummonAction::link_materials_type& selection,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor
		) noexcept -> result_type<LinkSummonPlan>;

		// 先将素材同批送墓,再放置目标,召唤是否成立由共用的宣言和响应流程决定
		[[nodiscard]] static auto place(LinkSummonPlan& plan, state::State& state, execution::PendingEventList& events) noexcept -> result_type<SummonPlacement>;
	};
}
