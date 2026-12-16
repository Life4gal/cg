#pragma once

#include <coroutine>
#include <functional>
#include <optional>
#include <vector>

#include <cg/execution/decision.hpp>
#include <cg/execution/value.hpp>

namespace cg::execution
{
	// 同步决策接口,每次调用必须立即答复
	// 实现方只能在回调内访问候选
	class ImmediateDecisionProvider
	{
	public:
		ImmediateDecisionProvider() noexcept = default;

		ImmediateDecisionProvider(const ImmediateDecisionProvider&) noexcept = delete;
		auto operator=(const ImmediateDecisionProvider&) noexcept -> ImmediateDecisionProvider& = delete;
		ImmediateDecisionProvider(ImmediateDecisionProvider&&) noexcept = default;
		auto operator=(ImmediateDecisionProvider&&) noexcept -> ImmediateDecisionProvider& = default;

		virtual ~ImmediateDecisionProvider() noexcept = default;

		// 必发组必须返回全部索引;选发组可返回空
		[[nodiscard]] virtual auto choose_triggers(const TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> = 0;

		// 连锁窗口:返回要追加的候选下标;返回空 = 放过本次优先权
		[[nodiscard]] virtual auto choose_chain(const ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> = 0;

		// 返回本次卷回的候选下标,包括选择放弃时
		[[nodiscard]] virtual auto choose_replay(const AttackReplayDecision& decision) noexcept -> std::size_t = 0;

		[[nodiscard]] virtual auto select_cards(const CardSelectionDecision& decision) noexcept -> Group = 0;

		// 选择怪兽区域(主怪兽区/额外怪兽区的候选由调用方限定)
		[[nodiscard]] virtual auto select_monster_location(const MonsterLocationDecision& decision) noexcept -> std::optional<domain::MonsterLocation> = 0;

		// 怪兽落点确定后仍有多种合法表示形式时询问
		[[nodiscard]] virtual auto select_monster_position(const MonsterPositionDecision& decision) noexcept -> std::optional<domain::Position> = 0;
	};

	// 同一局最多有一处等待
	// 帧归任务所有,这里仅借用恢复位置和候选
	// 驱动按地址访问本局等待点,挂起和恢复期间地址必须稳定
	class DecisionWait
	{
		friend class DecisionDriver;

	public:
		using indices_type = std::vector<std::size_t>;

	private:
		std::optional<Decision> question_;
		std::coroutine_handle<> continuation_;
		indices_type answer_;

		[[nodiscard]] auto accepts(const indices_type& indices) const noexcept -> bool;

	public:
		DecisionWait() noexcept = default;

		DecisionWait(const DecisionWait&) noexcept = delete;
		auto operator=(const DecisionWait&) noexcept -> DecisionWait& = delete;
		DecisionWait(DecisionWait&&) noexcept = delete;
		auto operator=(DecisionWait&&) noexcept -> DecisionWait& = delete;

		~DecisionWait() noexcept = default;

		[[nodiscard]] auto question() const noexcept -> const std::optional<Decision>&;
		[[nodiscard]] auto resume(domain::Player player, indices_type indices) noexcept -> bool;
	};

	// 将规则询问交给同步决策接口或会话等待点
	// 同步结果保持原值,由原调用方处理非法选择,会话答复在恢复前核对下标
	class DecisionDriver
	{
	public:
		//

	private:
		ImmediateDecisionProvider* provider_;
		DecisionWait* wait_;

		[[nodiscard]] auto suspend(Decision question, std::coroutine_handle<> continuation) const noexcept -> bool;

		// 触发效果
		[[nodiscard]] auto answer(const TriggerOrderDecision& question) const noexcept -> DecisionWait::indices_type;
		// 连锁
		[[nodiscard]] auto answer(const ChainResponseDecision& question) const noexcept -> std::optional<std::size_t>;
		// 攻击
		[[nodiscard]] auto answer(const AttackReplayDecision& question) const noexcept -> std::size_t;
		// 选卡
		[[nodiscard]] auto answer(const CardSelectionDecision& question) const noexcept -> Group;
		// 选位置
		[[nodiscard]] auto answer(const MonsterLocationDecision& question) const noexcept -> std::optional<domain::MonsterLocation>;
		// 选表示形式
		[[nodiscard]] auto answer(const MonsterPositionDecision& question) const noexcept -> std::optional<domain::Position>;

		template<typename Question>
		class Awaiter
		{
		public:
			std::reference_wrapper<const DecisionDriver> driver;
			Question question;

			[[nodiscard]] auto await_ready() const noexcept -> bool
			{
				return driver.get().provider_ != nullptr;
			}

			[[nodiscard]] auto await_suspend(const std::coroutine_handle<> continuation) const noexcept -> bool
			{
				return driver.get().suspend(question, continuation);
			}

			[[nodiscard]] auto await_resume() const noexcept
			{
				return driver.get().answer(question);
			}
		};

	public:
		explicit DecisionDriver(ImmediateDecisionProvider& provider) noexcept;
		explicit DecisionDriver(DecisionWait& wait) noexcept;

		template<typename Question>
		[[nodiscard]] auto ask(Question question) const & noexcept -> Awaiter<Question>
		{
			return {*this, question};
		}
	};
}
