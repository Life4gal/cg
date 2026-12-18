#include <cg/flow/priority.hpp>

namespace cg::flow
{
	Priority::Priority(const domain::Player initiator) noexcept
		: origin_{initiator},
		  holder_{Role::INITIATOR},
		  passed_{false} {}

	auto Priority::holder() const noexcept -> Role
	{
		return holder_;
	}

	auto Priority::holder_player() const noexcept -> domain::Player
	{
		if (holder_ == Role::INITIATOR)
		{
			return origin_;
		}

		return domain::opponent_of(origin_);
	}

	auto Priority::both_passed() const noexcept -> bool
	{
		// 优先权转一圈回到发起者,且发起者这次也放弃了
		return holder_ == Role::INITIATOR && passed_;
	}

	auto Priority::pass() noexcept -> void
	{
		if (both_passed())
		{
			return;
		}

		passed_ = true;
		if (holder_ == Role::INITIATOR)
		{
			holder_ = Role::RESPONDER;
		}
		else
		{
			holder_ = Role::INITIATOR;
		}
	}

	auto Priority::transfer() noexcept -> void
	{
		// 发动者是当前持有者;对方接手成为新的发起者,角色重新锚定
		origin_ = domain::opponent_of(holder_player());

		holder_ = Role::INITIATOR;
		passed_ = false;
	}
}
