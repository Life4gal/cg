#pragma once

#include <optional>
#include <vector>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/trigger_source.hpp>

namespace cg::dsl
{
	// 触发源列表(或关系;至少一个;如「召唤·特殊召唤成功时」)
	class TriggerSourceList : public std::vector<TriggerSource>
	{
	public:
		using vector::vector;
	};

	enum class TriggerTiming : std::uint8_t
	{
		// 选发「时」和指定「时」的卡片发动要求最后处理,必发诱发不受此限
		WHEN,
		// 不受此限(即"xxx场合")
		IF,
	};

	// 触发条件:事件/期间 + WHEN/IF + 附加条件
	class TriggerSpec
	{
	public:
		// 触发源(或关系;至少一个)
		TriggerSourceList sources;
		// 触发时附加条件(事件结果的约束,如"送入墓地");满足才成为触发
		std::optional<Expression> condition;
		// WHEN|IF
		TriggerTiming timing;

		[[nodiscard]] auto operator==(const TriggerSpec&) const -> bool = default;
	};
}
