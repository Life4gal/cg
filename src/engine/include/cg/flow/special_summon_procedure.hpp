#pragma once

#include <functional>
#include <optional>
#include <span>

#include <cg/domain/summon.hpp>
#include <cg/dsl/special_summon.hpp>
#include <cg/execution/event.hpp>
#include <cg/execution/frame.hpp>
#include <cg/flow/duel_action.hpp>
#include <cg/flow/rejection.hpp>

namespace cg::execution
{
	class EffectExecutor;
}

namespace cg::state
{
	class State;
}

namespace cg::flow
{
	// 完整动作通过校验后只保留本次支付与放置所需的数据
	class SpecialSummonProcedure
	{
	public:
		state::reference_slot_type card;
		domain::MonsterPlacement placement;
		domain::SummonMethod method;
		std::optional<dsl::SpecialSummonRoute> limit;
		std::reference_wrapper<const dsl::StatementList> cost;
		execution::Frame frame;

		[[nodiscard]] static auto prepare(
			const SpecialSummonAction& action,
			domain::Player player,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor,
			std::span<const domain::CardCode> used
		) noexcept -> result_type<SpecialSummonProcedure>;

		// 支付后再读取出场前的位置,展示的卡片不计作召唤素材
		[[nodiscard]] auto place(state::State& state, const execution::EffectExecutor& executor, execution::EventWindowList& windows) noexcept -> result_type<domain::Placement>;
	};
}
