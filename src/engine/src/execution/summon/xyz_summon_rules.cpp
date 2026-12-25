#include <cg/execution/summon/xyz_summon_rules.hpp>

#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>

namespace cg::execution
{
	auto XyzSummonRules::build_requirement(
		const state::reference_slot_type source,
		const dsl::XyzProcedure& procedure,
		const std::span<const state::reference_slot_type> candidates,
		const CardStateResolver& resolver,
		const Interpreter& interpreter
	) noexcept -> XyzRequirement
	{
		const auto player = source.get().controller();
		const auto* standard = std::get_if<dsl::XyzProcedure::Standard>(&procedure.method);
		XyzRequirement result
		{
				.overlay = !standard,
				.count = standard ? standard->count : XyzRequirement::size_type{1},
				.candidates = {}
		};

		for (const auto card: candidates)
		{
			if (!ExtraSummonRules::eligible_material(card, player, resolver) ||
			    resolver.effective_contains_subtype(card, domain::CardSubtype::TOKEN_MONSTER))
			{
				continue;
			}

			// 印刷手续只接受有等级的素材,叠放手续不要求宿主已有素材
			if (standard && (resolver.effective_monster_level(card) != std::to_underlying(standard->level) || !card.get().overlays().empty()))
			{
				continue;
			}

			Context context{player, source};
			context.mode = InvokeMode::DRY_RUN;

			const auto value = interpreter.evaluate_scoped(procedure.material, card, context);
			if (!value.has_value())
			{
				continue;
			}

			if (const auto* allowed = std::get_if<Boolean>(&*value);
				!allowed || !*allowed)
			{
				continue;
			}

			result.candidates.push_back(ExtraSummonRules::slot_of(card));
		}
		return result;
	}
}
