#pragma once

#include <cg/dsl/identity.hpp>
#include <cg/dsl/effect.hpp>
#include <cg/dsl/summon_procedure.hpp>

namespace cg::dsl
{
	// ================================================================
	// 卡脚本: 卡的身份 + 召唤手续 + 效果
	// ================================================================

	class CardScript
	{
	public:
		// 卡牌身份
		CardIdentity identity;
		// 召唤手续
		SummonProcedureList summons;
		// 效果
		EffectList effects;
	};
}
