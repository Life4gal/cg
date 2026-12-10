#pragma once

#include <cg/domain/player.hpp>

namespace cg::flow
{
	// 一个窗口内的优先权:双方连续放弃后才关闭
	// - 轻量值类型:每个窗口现构造一个,构造即开窗
	// - 角色相对"窗口发起者"定义,发起者与当前持有者都由它自己回答,不依赖外部配对
	// - 放弃 -> 交给对方;对方也放弃 -> 关闭(优先权转一圈回到发起者)
	// - 有人发动效果 -> 交给发动者的对方,对方成为新的发起者,放弃记录清零
	class Priority
	{
	public:
		// 相对窗口发起者的身份
		enum class Role : std::uint8_t
		{
			// 发起者(开窗时先持有优先权,也是转一圈后最后放弃的那个)
			INITIATOR,
			// 应对方
			RESPONDER,
		};

	private:
		// 窗口发起者(绝对玩家;角色按它定义)
		domain::Player origin_;
		// 当前持有者
		Role holder_;
		// 上一个持有者是否已放弃
		bool passed_;

	public:
		// 构造即开窗:initiator 先持有优先权
		explicit Priority(domain::Player initiator) noexcept;

		// 当前持有者(相对发起者)
		[[nodiscard]] auto holder() const noexcept -> Role;

		// 当前持有者的绝对代号
		[[nodiscard]] auto holder_player() const noexcept -> domain::Player;

		// 双方是否都已放弃
		[[nodiscard]] auto both_passed() const noexcept -> bool;

		// 放弃优先权:交给对方
		auto pass() noexcept -> void;

		// 持有者发动了效果:交给对方,对方成为新的发起者
		auto transfer() noexcept -> void;
	};
}
