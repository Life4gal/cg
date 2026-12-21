#pragma once

#include <cstdint>

namespace cg::flow
{
	// 可提交的动作种类(与 flow::CatalogActionPayload 的候选一一对应)
	enum class CatalogAction : std::uint8_t
	{
		// ---- 流程 ----
		// 推进阶段(含结束回合)
		ADVANCE_PHASE,

		// ---- 出场 ----
		// 通常召唤/盖放/上级召唤
		// 通常召唤/上级召唤(表侧攻击)
		NORMAL_SUMMON,
		// 盖放(里侧守备)
		SET_SUMMON,
		// 反转召唤
		FLIP_SUMMON,

		// ---- 场上形态 ----
		// 变更表示形式
		CHANGE_POSITION,

		// ---- 战斗 ----
		// 攻击宣言
		DECLARE_ATTACK,

		// ---- 发动与盖放 ----
		// 发动卡/效果
		ACTIVATE,
		// 盖放魔法/陷阱
		SET_SPELL_TRAP,
	};

	[[nodiscard]] constexpr auto is_normal_summon(const CatalogAction action) noexcept -> bool
	{
		return action == CatalogAction::NORMAL_SUMMON || action == CatalogAction::SET_SUMMON;
	}
}
