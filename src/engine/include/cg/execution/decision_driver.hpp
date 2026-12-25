#pragma once

#include <coroutine>
#include <functional>
#include <optional>
#include <vector>

#include <cg/execution/decision.hpp>
#include <cg/execution/task.hpp>
#include <cg/execution/value.hpp>

namespace cg::execution
{
	// 同一局最多有一处等待
	// 帧归任务所有,这里仅借用恢复位置和候选
	// 驱动按地址访问本局等待点,挂起和恢复期间地址必须稳定
	class DecisionWait
	{
		friend class DecisionDriver;

	public:
		using indices_type = std::vector<std::size_t>;

		using responder_context_type = void*;
		using responder_type = auto(*)(responder_context_type context, const Decision& decision) noexcept -> indices_type;

	private:
		std::optional<Decision> question_;
		std::coroutine_handle<> continuation_;
		indices_type answer_;

		responder_context_type responder_context_;
		responder_type responder_;

		[[nodiscard]] auto accepts(const indices_type& indices) const noexcept -> bool;
		auto resume_answer(indices_type indices) noexcept -> void;
		auto observe(const Decision& question) const noexcept -> void;
		[[nodiscard]] auto answer_automatically() noexcept -> bool;

	public:
		DecisionWait() noexcept
			: DecisionWait{nullptr, nullptr} {}

		DecisionWait(const responder_context_type responder_context, const responder_type responder) noexcept
			: responder_context_{responder_context},
			  responder_{responder} {}

		DecisionWait(const DecisionWait&) noexcept = delete;
		auto operator=(const DecisionWait&) noexcept -> DecisionWait& = delete;
		DecisionWait(DecisionWait&&) noexcept = delete;
		auto operator=(DecisionWait&&) noexcept -> DecisionWait& = delete;

		~DecisionWait() noexcept = default;

		[[nodiscard]] auto question() const noexcept -> const std::optional<Decision>&;
		[[nodiscard]] auto resume(domain::Player player, indices_type indices) noexcept -> bool;
	};

	// 所有规则询问都经等待点挂起
	// 离线调度器可在任务挂起后立即答复
	class DecisionDriver
	{
	public:
		template<typename Question>
		class Awaiter
		{
		public:
			std::reference_wrapper<const DecisionDriver> driver;
			Question question;

			// ReSharper disable once CppMemberFunctionMayBeStatic
			[[nodiscard]] auto await_ready() const noexcept -> bool
			{
				return false;
			}

			[[nodiscard]] auto await_suspend(const std::coroutine_handle<> continuation) const noexcept -> bool
			{
				return driver.get().suspend(question, continuation);
			}

			[[nodiscard]] auto await_resume() const noexcept -> auto
			{
				return driver.get().answer(question);
			}
		};

	private:
		std::reference_wrapper<DecisionWait> wait_;

		[[nodiscard]] auto suspend(Decision question, std::coroutine_handle<> continuation) const noexcept -> bool;

		// 触发效果
		[[nodiscard]] auto answer(const TriggerOrderDecision& question) const noexcept -> DecisionWait::indices_type;
		// 连锁
		[[nodiscard]] auto answer(const ChainResponseDecision& question) const noexcept -> std::optional<std::size_t>;
		// 攻击
		[[nodiscard]] auto answer(const AttackReplayDecision& question) const noexcept -> std::size_t;
		// 空组表示合法放过,空值表示非法答复
		[[nodiscard]] auto answer(const CardSelectionDecision& question) const noexcept -> std::optional<Group>;
		// 超量素材
		[[nodiscard]] auto answer(const OverlaySelectionDecision& question) const noexcept -> std::optional<state::reference_slot_type>;
		// 选怪兽位置
		[[nodiscard]] auto answer(const MonsterLocationDecision& question) const noexcept -> std::optional<domain::AnyMonsterLocation>;
		// 选魔陷位置
		[[nodiscard]] auto answer(const SpellTrapLocationDecision& question) const noexcept -> std::optional<domain::SpellTrapLocation>;
		// 选怪兽表示形式
		[[nodiscard]] auto answer(const MonsterPositionDecision& question) const noexcept -> std::optional<domain::Position>;
		// 同调召唤材料
		[[nodiscard]] auto answer(const SynchroMaterialDecision& question) const noexcept -> DecisionWait::indices_type;
		// 连接召唤材料
		[[nodiscard]] auto answer(const LinkMaterialDecision& question) const noexcept -> DecisionWait::indices_type;
		// 选择超量手续(叠放还是标准超量)
		[[nodiscard]] auto answer(const XyzProcedureDecision& question) const noexcept -> std::optional<std::size_t>;
		// 超量召唤素材
		[[nodiscard]] auto answer(const XyzMaterialDecision& question) const noexcept -> DecisionWait::indices_type;

	public:
		explicit DecisionDriver(DecisionWait& wait) noexcept;

		DecisionDriver(const DecisionDriver&) noexcept = delete;
		auto operator=(const DecisionDriver&) noexcept -> DecisionDriver& = delete;
		DecisionDriver(DecisionDriver&&) noexcept = default;
		auto operator=(DecisionDriver&&) noexcept -> DecisionDriver& = delete;

		~DecisionDriver() noexcept = default;

		template<typename Question>
		[[nodiscard]] auto ask(Question question) const & noexcept -> Awaiter<Question>
		{
			return {*this, question};
		}

		template<typename T>
		[[nodiscard]] auto run(Task<T> task) const noexcept -> typename Task<T>::value_type
		{
			// 仅供离线即时应答器驱动
			// 交互会话应保留根任务并通过resume恢复
			task.start();
			while (!task.done())
			{
				if (!wait_.get().answer_automatically())
				{
					std::terminate();
				}
			}

			return task.await_resume();
		}
	};
}
