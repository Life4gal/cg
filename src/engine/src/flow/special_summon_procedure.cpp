#include <cg/flow/special_summon_procedure.hpp>

#include <algorithm>
#include <ranges>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/flow/player_session.hpp>
#include <cg/flow/duel.hpp>

namespace cg::flow
{
	namespace
	{
		// 已由脚本解析过的路线,返回本次成功后是否需要登记次数
		[[nodiscard]] auto check_limit(
			const dsl::CardScript& script,
			const dsl::SpecialSummonRoute& route,
			const state::reference_slot_type source,
			const state::Query& query,
			const std::span<const domain::CardCode> used
		) noexcept -> result_type<bool>
		{
			using enum domain::RejectReason;

			if (const auto* rule = std::get_if<dsl::SummonProcedureRef>(&route))
			{
				const auto limited = std::get<dsl::RuleSpecialProcedure>(script.summons[rule->index]).once_per_turn;
				if (limited && std::ranges::contains(used, rule->code))
				{
					return fail(ALREADY_PERFORMED, "special summon limit reached");
				}

				return limited;
			}

			const auto& effect = script.effects[std::get<dsl::EffectRef>(route).index];
			if (query.effects_negated(source) && !effect.properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT))
			{
				return fail(CANNOT_ACTIVATE, "special summon effect negated");
			}
			if (!query.can_use(source, effect))
			{
				return fail(ALREADY_PERFORMED, "effect usage limit reached");
			}

			return effect.usage.has_value();
		}
	}

	auto PlayerSession::special_summon_routes(const std::span<const state::reference_slot_type> hand) const noexcept -> SpecialSummonRouteViewList
	{
		const auto& duel = session_.get().duel_;
		const auto player = builder_.viewer();
		const auto& used = duel.turn_state_.limited_special_summons[std::to_underlying(player)];

		const state::Query query{duel.state()};
		const auto& interpreter = duel.executor_.interpreter();
		const auto& resolver = duel.executor_.state_resolver();

		SpecialSummonRouteViewList result{};
		for (std::size_t index = 0; index < hand.size(); ++index)
		{
			const auto card = hand[index];
			const auto code = card.get().code();
			if (!code.has_value())
			{
				continue;
			}

			const auto* script = duel.executor_.card_set().find_script(*code);
			if (script == nullptr || !resolver.contains_card_type(card, domain::CardType::MONSTER))
			{
				continue;
			}

			const auto project = [&](const dsl::SpecialSummonRoute& route) noexcept -> void
			{
				const auto* spec = script->find_special_summon(route);
				if (spec == nullptr || !check_limit(*script, route, card, query, used))
				{
					return;
				}

				SpecialSummonRouteView entry
				{
						.card =
						{
								.player = player,
								.zone = domain::Zone::HAND,
								.column = std::nullopt,
								.index = index
						},
						.route = route,
						.allow_defense = !resolver.contains_card_subtype(card, domain::CardSubtype::LINK),
						.requirement = SpecialSummonRouteView::NoSelection{}
				};
				if (spec->inputs.empty())
				{
					if (!interpreter.bind_special_summon(route, player, card, {}))
					{
						return;
					}
				}
				else
				{
					const auto options = interpreter.special_summon_selection(*spec, player, card);
					if (!options.has_value())
					{
						return;
					}

					auto& selection = entry.requirement.emplace<SpecialSummonRouteView::HandSelection>(options->min, options->max, CardLocations{});
					for (const auto candidate: options->candidates)
					{
						const auto found = std::ranges::find(hand, candidate);
						if (found == hand.end())
						{
							return;
						}

						selection.candidates.push_back(
							{
									.player = player,
									.zone = domain::Zone::HAND,
									.column = std::nullopt,
									.index = static_cast<std::size_t>(found - hand.begin())
							}
						);
					}
				}

				result.push_back(std::move(entry));
			};

			for (std::size_t i = 0; i < script->summons.size(); ++i)
			{
				project(dsl::SummonProcedureRef{.code = *code, .index = i});
			}
			for (const auto& effect: script->effects)
			{
				project(dsl::EffectRef{.code = *code, .index = effect.index});
			}
		}

		const auto extra = query.collect_zone_card(player, domain::Zone::EXTRA_DECK);
		if (extra.empty())
		{
			return result;
		}

		const auto field = query.collect_zones_card(player, domain::monster_zones);
		for (std::size_t index = 0; index < extra.size(); ++index)
		{
			const auto card = extra[index];
			const auto code = card.get().code();
			if (
				!code.has_value() ||
				!state::is_face_down(card) ||
				card.get().controller() != player ||
				!resolver.contains_card_subtype(card, domain::CardSubtype::SYNCHRO)
			)
			{
				continue;
			}

			const auto* script = duel.executor_.card_set().find_script(*code);
			if (!script)
			{
				continue;
			}

			for (std::size_t i = 0; i < script->summons.size(); ++i)
			{
				if (const auto* procedure = std::get_if<dsl::SynchroProcedure>(&script->summons[i]))
				{
					result.push_back(
						{
								.card =
								{
										.player = player,
										.zone = domain::Zone::EXTRA_DECK,
										.column = std::nullopt,
										.index = index
								},
								.route = dsl::SummonProcedureRef{.code = *code, .index = i},
								.allow_defense = true,
								.requirement = SpecialSummonProcedure::synchro_requirement(card, *procedure, field, duel.executor_),
						}
					);
				}
			}
		}

		return result;
	}

	auto SpecialSummonProcedure::prepare(
		const SpecialSummonAction& action,
		const domain::Player player,
		const HandleTable& handles,
		const state::State& state,
		const execution::EffectExecutor& executor,
		const std::span<const domain::CardCode> used
	) noexcept -> result_type<SpecialSummonProcedure>
	{
		using enum domain::RejectReason;

		const auto source = handles.resolve(action.card);
		if (!source.has_value() || !source->get().code())
		{
			return fail(INVALID_TARGET, "unknown special summon handle");
		}
		if (source->get().controller() != player)
		{
			return fail(NOT_YOUR_TURN, "not your card");
		}

		if (std::holds_alternative<SpecialSummonAction::synchro_materials_type>(action.parameters))
		{
			return prepare_synchro(*source, action, handles, state, executor);
		}

		const auto& groups = std::get<SpecialSummonAction::input_type>(action.parameters).groups;
		const auto* script = executor.card_set().find_script(*source->get().code());
		const auto* spec = script ? script->find_special_summon(action.route) : nullptr;
		if (!spec || groups.size() != spec->inputs.size() || !executor.state_resolver().contains_card_type(*source, domain::CardType::MONSTER))
		{
			return fail(INVALID_TARGET, "invalid special summon route or inputs");
		}

		const state::Query query{state};

		const auto limited = check_limit(*script, action.route, *source, query, used);
		if (!limited)
		{
			return std::unexpected{limited.error()};
		}

		// 当前自身手续只支持出场到己方主怪兽区,额外卡组另有素材与落点规则
		const auto* destination = std::get_if<domain::MonsterPlacement>(&action.placement);
		if (action.player != domain::RelativePlayer::SELF || !destination || !std::ranges::contains(domain::field_columns, destination->column) ||
		    state::is_field_zone(*source) || state::zone_of(*source) == domain::Zone::EXTRA_DECK)
		{
			return fail(INVALID_TARGET, "invalid special summon location");
		}
		if (destination->position != domain::Position::FACE_UP_ATTACK &&
		    (destination->position != domain::Position::FACE_UP_DEFENSE || executor.state_resolver().contains_card_subtype(*source, domain::CardSubtype::LINK)))
		{
			return fail(WRONG_POSITION, "invalid special summon position");
		}
		if (!query.is_location_empty(player, domain::MonsterLocation{destination->column}))
		{
			return fail(ZONE_OCCUPIED, "special summon zone occupied");
		}

		std::vector<execution::Group> inputs;
		inputs.reserve(groups.size());
		for (const auto& group: groups)
		{
			auto& selected = inputs.emplace_back();
			for (const auto handle: group)
			{
				const auto instance = handles.resolve(handle);
				if (!instance)
				{
					return fail(INVALID_TARGET, "unknown special summon input");
				}

				selected.push_back(*instance);
			}
		}

		const auto& interpreter = executor.interpreter();
		auto bindings = interpreter.bind_special_summon(action.route, player, *source, inputs);
		if (!bindings)
		{
			return fail(INVALID_TARGET, "special summon requirements not met");
		}

		if (!spec->cost.empty())
		{
			execution::Context trial{player, *source};
			trial.mode = execution::InvokeMode::DRY_RUN;
			trial.frame = *bindings;
			if (!interpreter.execute(spec->cost, trial))
			{
				return fail(INVALID_TARGET, "cannot pay special summon cost");
			}
		}

		return SpecialSummonProcedure
		{
				.card = *source,
				.placement = *destination,
				.method = std::holds_alternative<dsl::SummonProcedureRef>(action.route) ? domain::SummonMethod::RULE_SPECIAL : domain::SummonMethod::EFFECT_SPECIAL,
				.limit = *limited ? std::optional{action.route} : std::nullopt,
				.preparation = Payment{.cost = spec->cost, .frame = *std::move(bindings)},
		};
	}

	auto SpecialSummonProcedure::place(state::State& state, const execution::EffectExecutor& executor, execution::EventWindowList& windows) noexcept -> result_type<domain::Placement>
	{
		state::Modify modify{state};

		const auto player = card.get().controller();
		if (const auto* materials = std::get_if<state::reference_slots_type>(&preparation))
		{
			const auto first = windows.size();
			for (const auto material: *materials)
			{
				modify.move_to_graveyard(modify.acquire(material), {domain::Reason::SYNCHRO});
				windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, material);
			}

			windows.group_from(first);
		}
		else if (auto& payment = std::get<Payment>(preparation);
			!payment.cost.get().empty())
		{
			execution::Context context{player, card};
			context.frame = std::move(payment.frame);
			context.mode = execution::InvokeMode::PAY_COST;

			if (!executor.interpreter().execute(payment.cost, context))
			{
				return fail(domain::RejectReason::RESOLUTION_FAILED, "special summon payment failed");
			}

			windows.append_range(context.pending_events | std::views::as_rvalue);
		}

		const auto from = card.get().placement();
		if (const auto* main = std::get_if<domain::MonsterPlacement>(&placement))
		{
			modify.move_to_monster(modify.acquire(card), player, {domain::Reason::SUMMON}, *main);
		}
		else
		{
			modify.move_to_extra_monster(modify.acquire(card), {domain::Reason::SUMMON}, std::get<domain::ExtraMonsterPlacement>(placement));
		}

		return from;
	}
}
