#include <cg/execution/decision_driver.hpp>

#include <algorithm>
#include <limits>

namespace cg::execution
{
	namespace
	{
		template<typename T>
		[[nodiscard]] auto single_choice(const std::span<const T> candidates, const DecisionWait::indices_type& indices) noexcept -> std::optional<T>
		{
			if (indices.size() != 1 || indices.front() >= candidates.size())
			{
				return std::nullopt;
			}

			return candidates[indices.front()];
		}
	}

	auto DecisionWait::accepts(const indices_type& indices) const noexcept -> bool
	{
		// 恢复之前校验整组,错误答复保留同一问题和协程
		if (const auto* materials = std::get_if<SynchroMaterialDecision>(&*question_))
		{
			return materials->selection.get().accepts(indices);
		}
		if (const auto* materials = std::get_if<XyzMaterialDecision>(&*question_))
		{
			return materials->selection.get().accepts(indices);
		}
		if (const auto* materials = std::get_if<LinkMaterialDecision>(&*question_))
		{
			return materials->selection.get().accepts(indices);
		}

		// 单选默认恰好一项,连锁可放过,必发组须给出完整顺序
		const auto count = std::visit(
			[]<typename Decision>(const Decision& decision)
			{
				if constexpr (requires { decision.selection.get().requirement; })
				{
					return decision.selection.get().requirement.candidates.size();
				}
				else
				{
					return decision.candidates.size();
				}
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

	auto DecisionWait::resume_answer(indices_type indices) noexcept -> void
	{
		question_.reset();
		answer_ = std::move(indices);
		std::exchange(continuation_, {}).resume();
	}

	auto DecisionWait::observe(const Decision& question) const noexcept -> void
	{
		if (responder_ != nullptr)
		{
			std::ignore = responder_(responder_context_, question);
		}
	}

	auto DecisionWait::answer_automatically() noexcept -> bool
	{
		if (!question_ || responder_ == nullptr)
		{
			return false;
		}

		// 仅离线测试适配器使用
		// 它在同一挂起点恢复任务,允许覆盖非法选择分支
		resume_answer(responder_(responder_context_, *question_));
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

		if (question_->player() != player)
		{
			return false;
		}

		if (!accepts(indices))
		{
			return false;
		}

		// 先摘除借用
		// 恢复后可能立即安装下一份请求,也可能释放整个子帧
		resume_answer(std::move(indices));

		return true;
	}

	auto DecisionDriver::suspend(Decision question, const std::coroutine_handle<> continuation) const noexcept -> bool
	{
		auto& wait = wait_.get();

		// 无候选响应与单项必发排序无需等待答复
		if (const auto* chain = std::get_if<ChainResponseDecision>(&question);
			chain && chain->candidates.empty())
		{
			wait.observe(question);
			wait.answer_.clear();
			return false;
		}

		if (const auto* triggers = std::get_if<TriggerOrderDecision>(&question);
			triggers && !triggers->optional && triggers->candidates.size() == 1)
		{
			wait.observe(question);
			wait.answer_ = {0};
			return false;
		}

		wait.question_.emplace(std::move(question));
		wait.continuation_ = continuation;
		return true;
	}

	auto DecisionDriver::answer(const TriggerOrderDecision&) const noexcept -> DecisionWait::indices_type
	{
		auto& wait = wait_.get();

		return std::exchange(wait.answer_, {});
	}

	auto DecisionDriver::answer(const ChainResponseDecision&) const noexcept -> std::optional<std::size_t>
	{
		const auto& wait = wait_.get();

		if (wait.answer_.empty())
		{
			return std::nullopt;
		}

		return wait.answer_.front();
	}

	auto DecisionDriver::answer(const AttackReplayDecision&) const noexcept -> std::size_t
	{
		const auto& wait = wait_.get();

		return wait.answer_.empty() ? std::numeric_limits<std::size_t>::max() : wait.answer_.front();
	}

	auto DecisionDriver::answer(const CardSelectionDecision& question) const noexcept -> std::optional<Group>
	{
		// 离线应答器可直接恢复任务,非法答复应使整次选卡失败
		const auto& indices = wait_.get().answer_;
		if (indices.size() < question.min || indices.size() > question.max || indices.size() > question.candidates.size())
		{
			return std::nullopt;
		}

		Group selected{};
		selected.reserve(indices.size());
		for (const auto index: indices)
		{
			if (index >= question.candidates.size())
			{
				return std::nullopt;
			}

			// 同一实例即使出现在不同下标也只能选一次
			const auto card = question.candidates[index];
			if (std::ranges::contains(selected, card))
			{
				return std::nullopt;
			}

			selected.push_back(card);
		}

		return selected;
	}

	auto DecisionDriver::answer(const OverlaySelectionDecision& question) const noexcept -> std::optional<state::reference_slot_type>
	{
		const auto& indices = wait_.get().answer_;
		if (indices.size() != 1 || indices.front() >= question.candidates.size())
		{
			return std::nullopt;
		}

		return question.candidates[indices.front()];
	}

	auto DecisionDriver::answer(const MonsterLocationDecision& question) const noexcept -> std::optional<domain::AnyMonsterLocation>
	{
		return single_choice(question.candidates, wait_.get().answer_);
	}

	auto DecisionDriver::answer(const SpellTrapLocationDecision& question) const noexcept -> std::optional<domain::SpellTrapLocation>
	{
		return single_choice(question.candidates, wait_.get().answer_);
	}

	auto DecisionDriver::answer(const MonsterPositionDecision& question) const noexcept -> std::optional<domain::Position>
	{
		return single_choice(question.candidates, wait_.get().answer_);
	}

	auto DecisionDriver::answer(const SynchroMaterialDecision& question) const noexcept -> DecisionWait::indices_type
	{
		if (const auto& indices = wait_.get().answer_;
			question.selection.get().accepts(indices))
		{
			return indices;
		}

		return {};
	}

	auto DecisionDriver::answer(const LinkMaterialDecision& question) const noexcept -> DecisionWait::indices_type
	{
		if (const auto& indices = wait_.get().answer_;
			question.selection.get().accepts(indices))
		{
			return indices;
		}

		return {};
	}

	auto DecisionDriver::answer(const XyzProcedureDecision& question) const noexcept -> std::optional<std::size_t>
	{
		const auto& indices = wait_.get().answer_;
		if (indices.size() != 1 || indices.front() >= question.candidates.size())
		{
			return std::nullopt;
		}

		return indices.front();
	}

	auto DecisionDriver::answer(const XyzMaterialDecision& question) const noexcept -> DecisionWait::indices_type
	{
		if (const auto& indices = wait_.get().answer_;
			question.selection.get().accepts(indices))
		{
			return indices;
		}

		return {};
	}

	DecisionDriver::DecisionDriver(DecisionWait& wait) noexcept
		: wait_{wait} {}
}
