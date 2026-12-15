#pragma once

#include <cg/dsl/identity.hpp>
#include <cg/dsl/effect.hpp>
#include <cg/dsl/summon_procedure.hpp>
#include <cg/dsl/state.hpp>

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
		// 脚本声明的私有状态键
		StateDeclarationList states;
		// 效果
		EffectList effects;
	};
}
