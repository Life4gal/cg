#pragma once

#include <functional>
#include <vector>

#include <cg/domain/player.hpp>

#include <cg/state/card.hpp>

#include <cg/execution/event.hpp>

namespace cg::execution
{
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
