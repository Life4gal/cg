#pragma once

#include <functional>
#include <vector>

namespace cg::state
{
	class CardInstance;

	// ============================================================================
	// 区域槽位约定:
	//
	// - 槽位卡牌可选:
	//  CardInstance* -> nullptr = 无卡
	//  !instance->has_identity() = 有卡但未知身份
	//  instance->has_identity() = 有卡且已知身份
	// - 槽位卡牌非可选:
	//  CardInstance&
	//  !instance.has_identity() = 有卡但未知身份
	//  instance.has_identity() = 有卡且已知身份
	// ============================================================================

	using optional_slot_type = const CardInstance*;
	using reference_slot_type = std::reference_wrapper<const CardInstance>;

	// 卡牌引用列表
	using reference_slots_type = std::vector<reference_slot_type>;

	// https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2024/p2944r3.html
	// 光定义CardInstance::operator==不够 :(

	[[nodiscard]] constexpr auto operator==(const CardInstance& lhs, const CardInstance& rhs) noexcept -> bool
	{
		return &lhs == &rhs;
	}

	[[nodiscard]] constexpr auto operator==(const reference_slot_type& lhs, const reference_slot_type& rhs) noexcept -> bool
	{
		return lhs.get() == rhs.get();
	}

	[[nodiscard]] constexpr auto operator==(const CardInstance& lhs, const reference_slot_type& rhs) noexcept -> bool
	{
		return lhs == rhs.get();
	}

	// 查看卡组顶部N张卡牌(仅查看,不移动)(目前没有好去处,先放这里)
	class PeekDeckResult
	{
	public:
		// 请求的数量
		reference_slots_type::size_type requested;
		// 获取到的卡牌(卡组数量不足则cards.size() < requested)
		reference_slots_type cards;

		[[nodiscard]] auto insufficient() const noexcept -> bool
		{
			return cards.size() < requested;
		}
	};
}
