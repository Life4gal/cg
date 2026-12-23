#pragma once

#include <functional>
#include <optional>
#include <span>

#include <cg/domain/summon.hpp>

#include <cg/dsl/summon_procedure.hpp>

#include <cg/execution/event.hpp>
#include <cg/execution/frame.hpp>
#include <cg/execution/synchro.hpp>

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
		class Payment
		{
		public:
			std::reference_wrapper<const dsl::StatementList> cost;
			execution::Frame frame;
		};

		state::reference_slot_type card;
		domain::AnyMonsterPlacement placement;
		domain::SummonMethod method;
		std::optional<dsl::SpecialSummonRoute> limit;

		// 仅在当前任务中保留支付帧或已核对的同调素材,不写入链环
		std::variant<Payment, state::reference_slots_type> preparation;

	private:
		[[nodiscard]] static auto prepare_synchro(
			state::reference_slot_type source,
			const SpecialSummonAction& action,
			const HandleTable& handles,
			const state::State& state,
			const execution::EffectExecutor& executor
		) noexcept -> result_type<SpecialSummonProcedure>;

	public:
		[[nodiscard]] static auto synchro_requirement(
			state::reference_slot_type source,
			const dsl::SynchroProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const execution::EffectExecutor& executor
		) noexcept -> execution::SynchroRequirement;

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
