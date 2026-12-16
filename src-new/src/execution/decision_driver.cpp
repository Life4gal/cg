#include <cg/execution/decision_driver.hpp>

#include <algorithm>
#include <ranges>

namespace cg::execution
{
	auto DecisionWait::accepts(const indices_type& indices) const noexcept -> bool
	{
		// 单选默认恰好一项,连锁可放过,必发组须给出完整顺序
		const auto count = std::visit(
			[](const auto& question)
			{
				return question.candidates.size();
			},
			*question_
		);
		std::size_t min = 1;
		std::size_t max = 1;
		if (std::holds_alternative<ChainResponseDecision>(*question_))
		{
			min = 0;
		}
		else if (const auto* cards = std::get_if<CardSelectionDecision>(&*question_))
		{
			min = cards->min;
			max = cards->max;
		}
		else if (const auto* triggers = std::get_if<TriggerOrderDecision>(&*question_))
		{
			min = triggers->optional ? 0 : count;
			max = count;
		}

		if (indices.size() < min || indices.size() > max || indices.size() > count)
		{
			return false;
		}

		for (auto it = indices.begin(); it != indices.end(); ++it)
		{
			if (*it >= count || std::ranges::find(indices.begin(), it, *it) != it)
			{
				return false;
			}
		}

		return true;
	}

	auto DecisionWait::question() const noexcept -> const std::optional<Decision>&
	{
		return question_;
	}

	auto DecisionWait::resume(const domain::Player player, indices_type indices) noexcept -> bool
	{
		if (!question_.has_value())
		{
			return false;
		}

		if (const auto p = std::visit(
				[](const auto& question)
				{
					return question.player;
				},
				*question_
			);
			p != player)
		{
			return false;
		}

		if (!accepts(indices))
		{
			return false;
		}

		// 先摘除借用
		// 恢复后可能立即安装下一份请求,也可能释放整个子帧
		question_.reset();
		answer_ = std::move(indices);

		std::exchange(continuation_, {}).resume();

		return true;
	}

	auto DecisionDriver::suspend(Decision question, const std::coroutine_handle<> continuation) const noexcept -> bool
	{
		// 会话跳过空响应和唯一必发的排序,同步回调仍能观察这些窗口
		if (const auto* chain = std::get_if<ChainResponseDecision>(&question);
			chain && chain->candidates.empty())
		{
			wait_->answer_.clear();
			return false;
		}

		if (const auto* triggers = std::get_if<TriggerOrderDecision>(&question);
			triggers && !triggers->optional && triggers->candidates.size() == 1)
		{
			wait_->answer_ = {0};
			return false;
		}

		wait_->question_.emplace(std::move(question));
		wait_->continuation_ = continuation;
		return true;
	}

	auto DecisionDriver::answer(const TriggerOrderDecision& question) const noexcept -> DecisionWait::indices_type
	{
		if (provider_)
		{
			return provider_->choose_triggers(question);
		}

		return std::move(wait_->answer_);
	}

	auto DecisionDriver::answer(const ChainResponseDecision& question) const noexcept -> std::optional<std::size_t>
	{
		if (provider_)
		{
			return provider_->choose_chain(question);
		}

		if (wait_->answer_.empty())
		{
			return std::nullopt;
		}

		return wait_->answer_.front();
	}

	auto DecisionDriver::answer(const AttackReplayDecision& question) const noexcept -> std::size_t
	{
		if (provider_)
		{
			return provider_->choose_replay(question);
		}

		return wait_->answer_.front();
	}

	auto DecisionDriver::answer(const CardSelectionDecision& question) const noexcept -> Group
	{
		if (provider_)
		{
			return provider_->select_cards(question);
		}

		auto selected =
				wait_->answer_ |
				std::views::transform(
					[&](const std::size_t index) noexcept -> state::reference_slot_type
					{
						return question.candidates[index];
					}
				) |
				std::ranges::to<Group::value_type>();

		return Group{std::move(selected)};
	}

	auto DecisionDriver::answer(const MonsterLocationDecision& question) const noexcept -> std::optional<domain::MonsterLocation>
	{
		if (provider_)
		{
			return provider_->select_monster_location(question);
		}

		return question.candidates[wait_->answer_.front()];
	}

	auto DecisionDriver::answer(const MonsterPositionDecision& question) const noexcept -> std::optional<domain::Position>
	{
		if (provider_)
		{
			return provider_->select_monster_position(question);
		}

		return question.candidates[wait_->answer_.front()];
	}

	DecisionDriver::DecisionDriver(ImmediateDecisionProvider& provider) noexcept
		: provider_{&provider},
		  wait_{nullptr} {}

	DecisionDriver::DecisionDriver(DecisionWait& wait) noexcept
		: provider_{nullptr},
		  wait_{&wait} {}
}
