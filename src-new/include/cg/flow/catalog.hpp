#pragma once

#include <optional>

#include <cg/domain/field.hpp>
#include <cg/domain/reject_reason.hpp>

#include <cg/dsl/effect_ref.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 可提交的动作种类
	enum class CatalogAction : std::uint8_t
	{
		// 推进阶段(含结束回合)
		ADVANCE_PHASE,
		// 通常召唤/盖放
		NORMAL_SUMMON,
		// 攻击宣言
		DECLARE_ATTACK,
		// 发动卡/效果
		ACTIVATE,
	};

	// 一条具体候选:通过判定就是可直接提交的动作
	// - available=false时给reason,显示端据此置灰并说明原因
	// - 各动作只填自己用得到的字段,其余为空
	class CatalogEntry
	{
	public:
		CatalogAction action;
		bool available;
		std::optional<domain::RejectReason> reason;

		// 动作主体(推进阶段没有主体)
		std::optional<Handle> card;

		// 攻击对象;空 = 直接攻击
		std::optional<Handle> target;

		// 通常召唤/上级召唤的落点
		std::optional<domain::MonsterPlacement> placement;

		// 上级召唤的祭品(通常召唤为空)
		std::vector<Handle> tributes;

		// 要发动的效果
		std::optional<dsl::EffectRef> effect;
	};
}
