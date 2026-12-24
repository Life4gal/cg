#include <cg/execution/summon/synchro_summon_rules.hpp>

#include <cg/state/query.hpp>
#include <cg/content/card_set.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>

namespace cg::execution
{
	namespace
	{
		[[nodiscard]] auto slot_of(const state::reference_slot_type card) noexcept -> domain::AnyMonsterLocation
		{
			const auto column = *domain::column_of(card.get().placement());
			if (state::zone_of(card) == domain::Zone::EXTRA_MONSTER)
			{
				return domain::ExtraMonsterLocation{column};
			}

			return domain::MonsterLocation{column};
		}
	}

	auto SynchroSummonRules::collect_field_occupancy(const state::State& state, const domain::Player player) noexcept -> ExtraSummonField
	{
		const state::Query query{state};

		ExtraSummonField result{};
		for (const auto card: query.collect_zone_card(player, domain::Zone::MONSTER))
		{
			result.main.add_with(*domain::column_of(card.get().placement()));
		}

		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = query.select_location_card(player, domain::ExtraMonsterLocation{column}))
			{
				if (const auto controller = card->controller();
					controller == player)
				{
					result.own_extra.add_with(column);
				}
				else
				{
					result.other_extra.add_with(column);
				}
			}
		}

		return result;
	}

	auto SynchroSummonRules::build_requirement(
		const state::reference_slot_type source,
		const dsl::SynchroProcedure& procedure,
		const std::span<const state::reference_slot_type> candidates,
		const CardStateResolver& resolver,
		const Interpreter& interpreter
	) noexcept -> SynchroRequirement
	{
		const auto player = source.get().controller();

		SynchroRequirement requirement
		{
				.level = resolver.origin_level(source),
				.min_non_tuners = procedure.min_non_tuners,
				.max_non_tuners = procedure.max_non_tuners,
				.candidates = {},
		};

		for (const auto card: candidates)
		{
			if (
				!state::is_monster_zone(card) ||
				!state::is_face_up(card) ||
				card.get().controller() != player ||
				!card.get().code() ||
				!resolver.contains_card_type(card, domain::CardType::MONSTER)
			)
			{
				continue;
			}

			// 阶级和连接值不是等级,暂不支持衍生物消失、灵摆改道及旧叠放素材清算
			const auto tags = resolver.card_subtypes(card);
			if (
				!tags.intersect({domain::CardSubtype::XYZ, domain::CardSubtype::LINK, domain::CardSubtype::PENDULUM, domain::CardSubtype::TOKEN_MONSTER}).empty() ||
				!card.get().overlays().empty()
			)
			{
				continue;
			}

			const auto level = resolver.level(card);
			if (!level || level >= requirement.level)
			{
				continue;
			}

			Context context{player, source};
			context.mode = InvokeMode::DRY_RUN;

			const auto tuner = tags.contains(domain::CardSubtype::TUNER);
			const auto value = interpreter.evaluate_scoped(tuner ? procedure.tuner : procedure.non_tuner, card, context);
			if (!value.has_value())
			{
				continue;
			}

			if (const auto* allowed = std::get_if<Boolean>(&*value);
				!allowed || !*allowed)
			{
				continue;
			}

			requirement.candidates.push_back({.location = slot_of(card), .level = level, .tuner = tuner});
		}

		return requirement;
	}

	auto SynchroSummonRules::effect_route(const dsl::CardScript& script) noexcept -> std::expected<dsl::SummonProcedureRef, std::string_view>
	{
		std::optional<dsl::SummonProcedureRef> route;
		for (std::size_t i = 0; i < script.summons.size(); ++i)
		{
			if (!std::holds_alternative<dsl::SynchroProcedure>(script.summons[i]))
			{
				continue;
			}
			if (route)
			{
				return std::unexpected{"multiple synchro procedures are unsupported for effect summons"};
			}

			route = dsl::SummonProcedureRef{.code = script.identity.code, .index = i};
		}

		if (!route)
		{
			return std::unexpected{"no synchro procedure"};
		}

		return *route;
	}

	template<typename Visitor>
		requires std::is_invocable_r_v<bool, Visitor, SynchroSummonRules::Target>
	auto SynchroSummonRules::visit_available_targets(const domain::Player player, const state::CardRelation& required, Visitor visit) const noexcept -> void
	{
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

			const auto route = effect_route(*script);
			if (
				route.has_value() &&
				build_material_selection(player, {.card = card, .route = *route}, required) &&
				!std::invoke_r<bool>(visit, Target{.card = card, .route = *route})
			)
			{
				return;
			}
		}
	}

	SynchroSummonRules::SynchroSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept
		: state_{state},
		  cards_{cards},
		  resolver_{resolver},
		  interpreter_{interpreter} {}

	auto SynchroSummonRules::build_material_selection(const domain::Player player, const Target& target, const state::CardRelation& required) const noexcept -> std::optional<SynchroSelection>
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
			!resolver_.get().contains_card_subtype(card, domain::CardSubtype::SYNCHRO)
		)
		{
			return std::nullopt;
		}

		const auto* script = cards_.get().find_script(target.route.code);
		if (!script)
		{
			return std::nullopt;
		}

		const auto* procedure = std::get_if<dsl::SynchroProcedure>(script->find_summon(target.route));
		if (!procedure)
		{
			return std::nullopt;
		}

		const state::Query query{state_};

		const auto field = query.collect_zones_card(player, domain::monster_zones);
		auto rules = build_requirement(card, *procedure, field, resolver_, interpreter_);
		const auto found = std::ranges::find(rules.candidates, slot_of(required_card), &SynchroCandidate::location);
		if (found == rules.candidates.end())
		{
			return std::nullopt;
		}

		const auto index = static_cast<std::size_t>(found - rules.candidates.begin());
		SynchroSelection result{.requirement = std::move(rules), .field = collect_field_occupancy(state_, player), .required = index};
		if (!result.can_finish({}))
		{
			return std::nullopt;
		}

		return result;
	}

	auto SynchroSummonRules::has_available_target(const domain::Player player, const state::CardRelation& required) const noexcept -> bool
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

	auto SynchroSummonRules::available_targets(const domain::Player player, const state::CardRelation& required) const noexcept -> std::vector<Target>
	{
		std::vector<Target> result;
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
}
