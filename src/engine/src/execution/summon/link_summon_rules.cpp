#include <cg/execution/summon/link_summon_rules.hpp>

#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/content/card_set.hpp>

namespace cg::execution
{
	auto LinkSummonRules::collect_field(const state::State& state, const domain::Player player, const CardStateResolver& resolver) noexcept -> LinkField
	{
		const state::Query query{state};

		LinkField result{player};
		for (const auto side: {player, domain::opponent_of(player)})
		{
			for (const auto card: query.collect_zones_card(side, domain::monster_zones))
			{
				const auto slot = ExtraSummonRules::slot_of(card);
				const auto controller = card.get().controller();
				const auto link_markers = state::is_face_up(card) ? resolver.origin_monster_link_marker(card) : LinkField::markers_type{};

				result.add(slot, controller, link_markers);
			}
		}

		return result;
	}

	auto LinkSummonRules::build_requirement(
		const state::reference_slot_type source,
		const dsl::LinkProcedure& procedure,
		const std::span<const state::reference_slot_type> candidates,
		const CardStateResolver& resolver,
		const Interpreter& interpreter
	) noexcept -> LinkRequirement
	{
		const auto player = source.get().controller();
		const auto target = resolver.origin_monster_link_marker(source);
		LinkRequirement result
		{
				.target = target,
				.min_materials = procedure.min_materials,
				.max_materials = procedure.max_materials.value_or(static_cast<LinkRequirement::size_type>(target.size())),
				.candidates = {}
		};

		for (const auto card: candidates)
		{
			if (const auto* monster = resolver.origin_monster_kind(card);
				!ExtraSummonRules::eligible_material(card, player, resolver) ||
				!monster ||
				monster->cannot_be_link_material ||
				resolver.effective_contains_any_subtypes(card, {domain::CardSubtype::TOKEN_MONSTER, domain::CardSubtype::PENDULUM})
			)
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

	template<typename Visitor>
		requires std::is_invocable_r_v<bool, Visitor, LinkSummonRules::Target>
	auto LinkSummonRules::visit_available_targets(const domain::Player player, const state::CardRelation& required, Visitor visitor) const noexcept -> void
	{
		if (!required.related())
		{
			return;
		}

		for (const state::Query query{state_};
		     const auto card: query.collect_zone_card(player, domain::Zone::EXTRA_DECK))
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				continue;
			}

			const auto* script = cards_.get().find_script(*code);
			if (!script)
			{
				continue;
			}

			// 只选择实例,和效果后同调一样不让玩家在同一实例的多条手续间猜选
			const auto& routes = script->summons;
			const auto is_link = [](const dsl::SummonProcedure& route) noexcept -> bool
			{
				return std::holds_alternative<dsl::LinkProcedure>(route);
			};
			const auto route = std::ranges::find_if(routes, is_link);
			if (route == routes.end() || std::ranges::any_of(route + 1, routes.end(), is_link))
			{
				continue;
			}

			const Target target
			{
					.card = card,
					.route = {.code = *code, .index = static_cast<std::size_t>(route - routes.begin())}
			};
			if (build_material_selection(player, target, required) && !std::invoke(visitor, target))
			{
				return;
			}
		}
	}

	LinkSummonRules::LinkSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept
		: state_{state},
		  cards_{cards},
		  resolver_{resolver},
		  interpreter_{interpreter} {}

	auto LinkSummonRules::build_material_selection(const domain::Player player, const Target& target, const state::CardRelation& required) const noexcept -> std::optional<LinkSelection>
	{
		const auto card = target.card;
		const auto required_card = required.card();
		if (
			!required.related() ||
			!state::is_monster_zone(required_card) ||
			!state::is_face_up(required_card) ||
			required_card.get().controller() != player ||
			state::zone_of(card) != domain::Zone::EXTRA_DECK ||
			!state::is_face_down(card) ||
			card.get().controller() != player ||
			card.get().owner() != player ||
			card.get().code() != target.route.code ||
			!resolver_.get().effective_contains_subtype(card, domain::CardSubtype::LINK)
		)
		{
			return std::nullopt;
		}

		const auto* script = cards_.get().find_script(target.route.code);
		if (!script)
		{
			return std::nullopt;
		}

		const auto* procedure = std::get_if<dsl::LinkProcedure>(script->find_summon(target.route));
		if (!procedure)
		{
			return std::nullopt;
		}

		const state::Query query{state_};

		const auto field_cards = query.collect_zones_card(player, domain::monster_zones);
		auto requirement = build_requirement(card, *procedure, field_cards, resolver_, interpreter_);
		const auto required_slot = ExtraSummonRules::slot_of(required_card);
		const auto found = std::ranges::find(requirement.candidates, required_slot);
		if (found == requirement.candidates.end() || !requirement.valid_range())
		{
			return std::nullopt;
		}

		const auto index = static_cast<std::size_t>(found - requirement.candidates.begin());
		LinkSelection selection
		{
				.requirement = std::move(requirement),
				.field = collect_field(state_, player, resolver_),
				.required = index
		};
		if (!selection.can_finish({}))
		{
			return std::nullopt;
		}

		return selection;
	}

	auto LinkSummonRules::available_targets(const domain::Player player, const state::CardRelation& required) const noexcept -> std::vector<Target>
	{
		std::vector<Target> result{};
		visit_available_targets(
			player,
			required,
			[&](const Target& target) noexcept -> bool
			{
				result.push_back(target);
				return true;
			}
		);

		return result;
	}

	auto LinkSummonRules::has_available_target(const domain::Player player, const state::CardRelation& required) const noexcept -> bool
	{
		bool found = false;
		visit_available_targets(
			player,
			required,
			[&](const Target&) noexcept -> bool
			{
				found = true;
				return false;
			}
		);

		return found;
	}
}
