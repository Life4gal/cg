#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <cg/domain/player.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/state/card.hpp>

#include <cg/execution/event.hpp>

namespace cg::execution
{
	// 能否发动
	enum class Feasibility : std::uint8_t
	{
		// 条件成立、代价可支付、对象可选定
		FEASIBLE,
		// 确定不可行
		INFEASIBLE,
		// 判定需要本地未知信息(投影执行):不猜可行或不可行,交给权威方
		UNKNOWN,
	};

	// 发动判定结果
	class ActivationCheck
	{
	public:
		Feasibility verdict;
		// 仅 INFEASIBLE 时有意义
		std::optional<domain::RejectReason> reason;

		[[nodiscard]] auto feasible() const noexcept -> bool
		{
			return verdict == Feasibility::FEASIBLE;
		}

		[[nodiscard]] auto rejected() const noexcept -> bool
		{
			return verdict == Feasibility::INFEASIBLE;
		}
	};

	// 已触发的效果候选:由EffectExecutor生成,Duel使用
	class TriggeredEffect
	{
	public:
		domain::Player controller;
		bool optional;
		// 诱发顺序确定后,前环的代价可能使后续候选离开触发时的区域
		state::CardRelation instance;

		std::reference_wrapper<const dsl::Effect> effect;

		// 触发事件快照(保留到结算,供event_* 查询)
		EventWindow window;
	};

	class TriggeredEffectList : public std::vector<TriggeredEffect>
	{
	public:
		using vector::vector;
	};
}
