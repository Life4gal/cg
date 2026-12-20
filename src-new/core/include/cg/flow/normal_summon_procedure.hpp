#pragma once

#include <functional>
#include <optional>
#include <span>

#include <cg/domain/summon.hpp>

#include <cg/execution/action.hpp>
#include <cg/execution/task.hpp>
#include <cg/execution/event.hpp>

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
	// 本环已选定的怪兽和表示
	// 祭品和落点在实际执行手续时确定
	class NormalSummonChoice
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		domain::Position position;
		bool consume_turn_limit;
	};

	// 只借用本次手续需要的对象
	// 回合次数、连锁调度和宣言响应由Duel处理
	class NormalSummonProcedure
	{
	public:
		//

	private:
		std::reference_wrapper<state::State> state_;
		std::reference_wrapper<const execution::CardStateResolver> resolver_;
		std::reference_wrapper<const execution::DecisionDriver> decisions_;

	public:
		NormalSummonProcedure(state::State& state, const execution::CardStateResolver& resolver, const execution::DecisionDriver& decisions) noexcept;

		[[nodiscard]] auto choose(const execution::AdditionalNormalSummonRequestAction& request) const noexcept -> execution::Task<std::optional<NormalSummonChoice>>;
		// 无法完成手续时返回空值,免解放时返回空列表
		[[nodiscard]] auto select_tributes(const NormalSummonChoice& summon) const noexcept -> execution::Task<std::optional<state::reference_slots_type>>;
		// 调用方已核对祭品和次数,主动操作已校验指定列,效果召唤在解放后询问实际空位
		[[nodiscard]] auto place(
			const NormalSummonChoice& choice,
			std::span<const state::reference_slot_type> tributes,
			execution::PendingEventList& events,
			std::optional<domain::FieldColumn> column = std::nullopt
		) const noexcept -> execution::Task<bool>;
	};
}
