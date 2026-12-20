#include <cg/execution/event.hpp>

#include <cg/dsl/statement.hpp>

namespace cg::execution
{
	auto PendingEventList::group_from(const size_type first) noexcept -> void
	{
		for (auto index = first + 1; index < size(); ++index)
		{
			(*this)[index].same_batch = true;
		}
	}

	auto PendingEventList::group_from(const size_type first, const dsl::Conjunction conjunction) noexcept -> void
	{
		// 一次动作可产生多条记录,同一效果只对这批记录触发一次
		group_from(first);

		// 只有执行到标有连接词的动作才划分时点
		// 抽卡后再加攻即使没有新增事件,也会错过抽卡时点
		if (conjunction == dsl::Conjunction::THEN || conjunction == dsl::Conjunction::ALSO_AFTER_THAT)
		{
			break_effect(first);
		}
		else if (
			conjunction != dsl::Conjunction::NONE &&
			first != 0 &&
			first < size() &&
			(*this)[first - 1].stage == PendingEvent::Stage::CURRENT
		)
		{
			// 同时处理时,把本次动作的第一条记录接入前一批,不跨越代价或已结束的时点
			(*this)[first].same_batch = true;
		}
	}

	auto PendingEventList::break_effect(const size_type before) noexcept -> void
	{
		for (auto index = before; index != 0 && (*this)[index - 1].stage == PendingEvent::Stage::CURRENT; --index)
		{
			(*this)[index - 1].stage = PendingEvent::Stage::EARLIER;
		}
	}

	auto EventWindowList::group_from(const size_type first) noexcept -> void
	{
		for (auto index = first + 1; index < size(); ++index)
		{
			(*this)[index].same_batch = true;
		}
	}

	auto EventWindowList::break_effect() noexcept -> void
	{
		for (auto& window: *this)
		{
			window.current = false;
		}
	}
}
