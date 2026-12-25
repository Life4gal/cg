#include <cg/execution/summon/xyz_summon_rules.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/content/card_set.hpp>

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

	XyzSummonRules::XyzSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept
		: state_{state},
		  cards_{cards},
		  resolver_{resolver},
		  interpreter_{interpreter} {}

	template<typename Visitor>
		requires std::is_invocable_r_v<bool, Visitor, XyzProcedureChoice>
	auto XyzSummonRules::visit_procedures(const domain::Player player, const state::reference_slot_type card, Visitor visitor) const noexcept -> void
	{
		const auto code = card.get().code();
		if (!code.has_value())
		{
			return;
		}

		const auto* script = cards_.get().find_script(*code);
		if (
			!script ||
			card.get().owner() != player ||
			card.get().controller() != player ||
			state::zone_of(card) != domain::Zone::EXTRA_DECK ||
			!state::is_face_down(card) ||
			!resolver_.get().effective_contains_subtype(card, domain::CardSubtype::XYZ)
		)
		{
			return;
		}

		const state::Query query{state_};

		const auto field = query.collect_zones_card(player, domain::monster_zones);
		for (std::size_t i = 0; i < script->summons.size(); ++i)
		{
			const auto& route = script->summons[i];
			const auto* procedure = std::get_if<dsl::XyzProcedure>(&route);
			if (!procedure || (dsl::limited_per_turn(route) && query.used_summon_procedure(player, *code)))
			{
				continue;
			}

			auto requirement = build_requirement(card, *procedure, field, resolver_, interpreter_);
			if (!requirement.can_complete({}))
			{
				continue;
			}

			XyzProcedureChoice choice
			{
					.route = {.code = *code, .index = i},
					.selection = {.requirement = std::move(requirement)}
			};
			if (!visitor(std::move(choice)))
			{
				return;
			}
		}
	}

	auto XyzSummonRules::can_summon(const domain::Player player, const state::reference_slot_type card) const noexcept -> bool
	{
		bool found = false;
		visit_procedures(
			player,
			card,
			[&](const XyzProcedureChoice&) noexcept -> bool
			{
				found = true;
				return false;
			}
		);

		return found;
	}

	auto XyzSummonRules::has_available_target(const domain::Player player) const noexcept -> bool
	{
		const state::Query query{state_};

		return std::ranges::any_of(
			query.collect_zone_card(player, domain::Zone::EXTRA_DECK),
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				return can_summon(player, card);
			}
		);
	}

	auto XyzSummonRules::available_targets(const domain::Player player) const noexcept -> state::reference_slots_type
	{
		const state::Query query{state_};

		// 先选额外实例,同一实例的多条手续在本环处理后再选
		auto cards = query.collect_zone_card(player, domain::Zone::EXTRA_DECK);
		std::erase_if(
			cards,
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				return !can_summon(player, card);
			}
		);

		return cards;
	}

	auto XyzSummonRules::available_procedures(const domain::Player player, const state::reference_slot_type card) const noexcept -> std::vector<XyzProcedureChoice>
	{
		std::vector<XyzProcedureChoice> result{};
		visit_procedures(
			player,
			card,
			[&](XyzProcedureChoice choice) noexcept -> bool
			{
				result.push_back(std::move(choice));
				return true;
			}
		);

		return result;
	}
}
