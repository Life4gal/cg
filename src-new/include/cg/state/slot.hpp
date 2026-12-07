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
}
