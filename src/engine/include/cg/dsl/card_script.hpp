#pragma once

#include <cg/dsl/identity.hpp>
#include <cg/dsl/effect.hpp>
#include <cg/dsl/special_summon_route.hpp>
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

		[[nodiscard]] auto find_summon(const SummonProcedureRef& ref) const noexcept -> const SummonProcedure*
		{
			if (ref.code != identity.code || ref.index >= summons.size())
			{
				return nullptr;
			}

			return &summons[ref.index];
		}

		[[nodiscard]] auto find_special_summon(const SpecialSummonRoute& route) const noexcept -> const SpecialSummonSpec*
		{
			if (const auto* ref = std::get_if<SummonProcedureRef>(&route))
			{
				const auto* proc = std::get_if<RuleSpecialProcedure>(find_summon(*ref));
				if (proc == nullptr)
				{
					return nullptr;
				}

				return &proc->spec;
			}

			if (const auto* ref = std::get_if<EffectRef>(&route))
			{
				if (ref->code != identity.code || ref->index >= effects.size())
				{
					return nullptr;
				}

				const auto* unclassified = std::get_if<UnclassifiedSpecialSummon>(&effects[ref->index].body);
				if (unclassified == nullptr)
				{
					return nullptr;
				}

				return &unclassified->spec;
			}

			std::unreachable();
		}
	};
}
