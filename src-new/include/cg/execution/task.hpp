#pragma once

#include <coroutine>
#include <exception>
#include <optional>

namespace cg::execution
{
	template<typename T>
	class TaskResult
	{
	public:
		using value_type = T;

	private:
		std::optional<value_type> result_;

	public:
		explicit TaskResult() noexcept
			: result_{std::nullopt} {}

		auto return_value(value_type value) noexcept -> void
		{
			result_.emplace(std::move(value));
		}

		[[nodiscard]] auto take() noexcept -> value_type
		{
			return std::move(*result_);
		}
	};

	template<>
	class TaskResult<void>
	{
	public:
		using value_type = void;

		// ReSharper disable once CppMemberFunctionMayBeStatic
		auto return_void() noexcept -> void {}

		// ReSharper disable once CppMemberFunctionMayBeStatic
		auto take() noexcept -> void {}
	};

	// 一次规则调用只有一个调用方
	// 父帧持有子任务,关闭根任务时按调用栈逆序析构
	// 调度只发生在最外层入口和玩家答复处,任务之间直接转交执行权
	template<typename T>
	class [[nodiscard]] Task
	{
	public:
		using result_type = TaskResult<T>;
		using value_type = typename result_type::value_type;

		class promise_type;

		using handle_type = std::coroutine_handle<promise_type>;

		class promise_type : public result_type
		{
			friend Task;

		public:
			class Final
			{
			public:
				// ReSharper disable once CppMemberFunctionMayBeStatic
				[[nodiscard]] auto await_ready() const noexcept -> bool
				{
					return false;
				}

				// ReSharper disable once CppMemberFunctionMayBeStatic
				[[nodiscard]] auto await_suspend(const handle_type self) const noexcept -> std::coroutine_handle<>
				{
					return self.promise().caller_;
				}

				// ReSharper disable once CppMemberFunctionMayBeStatic
				auto await_resume() const noexcept -> void {}
			};

		private:
			std::coroutine_handle<> caller_;

		public:
			promise_type() noexcept
				: caller_{std::noop_coroutine()} {}

			[[nodiscard]] auto get_return_object() noexcept -> Task
			{
				return Task{handle_type::from_promise(*this)};
			}

			// ReSharper disable once CppMemberFunctionMayBeStatic
			[[nodiscard]] auto initial_suspend() const noexcept -> std::suspend_always
			{
				return {};
			}

			// ReSharper disable once CppMemberFunctionMayBeStatic
			[[nodiscard]] auto final_suspend() const noexcept -> Final
			{
				return {};
			}

			// 规则拒绝和脚本错误都走返回值
			// ReSharper disable once CppMemberFunctionMayBeStatic
			[[noreturn]] auto unhandled_exception() const noexcept -> void
			{
				std::terminate();
			}
		};

	private:
		handle_type handle_;

		explicit Task(const handle_type handle) noexcept
			: handle_{handle} {}

	public:
		Task(const Task&) noexcept = delete;
		auto operator=(const Task&) noexcept -> Task& = delete;

		Task(Task&& other) noexcept
			: handle_{std::exchange(other.handle_, {})} {}

		auto operator=(Task&&) noexcept -> Task& = delete;

		~Task() noexcept
		{
			if (handle_)
			{
				handle_.destroy();
			}
		}

		// ReSharper disable once CppMemberFunctionMayBeStatic
		[[nodiscard]] auto await_ready() const noexcept -> bool
		{
			return false;
		}

		[[nodiscard]] auto await_suspend(const std::coroutine_handle<> caller) const noexcept -> std::coroutine_handle<>
		{
			handle_.promise().caller_ = caller;

			return handle_;
		}

		[[nodiscard]] auto await_resume() const noexcept -> value_type
		{
			if (!handle_.done())
			{
				std::terminate();
			}
			return handle_.promise().take();
		}

		auto start() noexcept -> void
		{
			handle_.resume();
		}

		[[nodiscard]] auto done() const noexcept -> bool
		{
			return handle_.done();
		}

		// 仅适用于不会等待外部输入的任务
		auto run() && noexcept -> value_type
		{
			start();
			return await_resume();
		}
	};
}
