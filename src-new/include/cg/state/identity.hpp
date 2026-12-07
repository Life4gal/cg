#pragma once

namespace cg::dsl
{
	class CardIdentity;
}

namespace cg::state
{
	// ================================================================
	// 卡牌身份:已知 / 未知
	// - 未知 = 该视角下看不到印刷内容(里侧卡),此时不允许读取任何印刷值
	// ================================================================

	class Identity
	{
	public:
		using identity_type = const dsl::CardIdentity*;

	private:
		identity_type identity_;

	public:
		// 未知
		constexpr Identity() noexcept
			: identity_{nullptr} {}

		// 已知
		constexpr explicit Identity(const dsl::CardIdentity& identity) noexcept
			: identity_{&identity} {}

		[[nodiscard]] constexpr auto known() const noexcept -> bool
		{
			return identity_ != nullptr;
		}

		// 未知时为空指针;调用方必须先判`known()`
		[[nodiscard]] constexpr auto get() const noexcept -> const dsl::CardIdentity*
		{
			return identity_;
		}

		[[nodiscard]] constexpr auto operator==(const Identity&) const noexcept -> bool = default;
	};
}
