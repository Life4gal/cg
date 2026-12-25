#include <cg/execution/handler.hpp>

#include <algorithm>
#include <array>
#include <ranges>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/content/card_set.hpp>
#include <cg/execution/movement.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/execution/summon/normal_summon_rules.hpp>
#include <cg/execution/summon/synchro_summon_rules.hpp>
#include <cg/execution/summon/xyz_summon_rules.hpp>
#include <cg/execution/summon/link_summon_rules.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		// 效果特召与仪式只开放主怪兽区,正式选区共用位置类型,不扩大合法落点
		[[nodiscard]] auto available_main_monster_zones(const state::State& state, const domain::Player player) noexcept -> std::vector<domain::AnyMonsterLocation>
		{
			const state::Query query{state};

			return query.collect_monster_empty_zone(player) | std::ranges::to<std::vector<domain::AnyMonsterLocation>>();
		}

		// 发动条件、结算选卡和实际特殊召唤共用正规召唤经历的检查
		// 选卡前可能还要送墓场上的对象,此处不能提前要求有空位
		[[nodiscard]] auto satisfies_revive_limit(const CardStateResolver& resolver, const state::CardInstance& card) noexcept -> bool
		{
			constexpr auto restricted = extra_deck_subtypes.add(domain::CardSubtype::RITUAL).add(domain::CardSubtype::SPECIAL_SUMMON);
			return card.properly_summoned() || !resolver.effective_contains_any_subtypes(card, restricted);
		}
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto has_free_main_monster_zone(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::HAS_FREE_MAIN_MONSTER_ZONE);

		const state::Query query{call.state};

		// 与实际落点使用相同的主怪兽区,只需找到一个空位
		return Boolean{
				std::ranges::any_of(
					domain::field_columns,
					[&](const domain::FieldColumn column) noexcept -> bool
					{
						return query.is_location_empty(context.controller, domain::MonsterLocation{.column = column});
					}
				)
		};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto can_link_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CAN_LINK_SUMMON);

		const auto* required = call.argument<Card>(0);
		if (!required)
		{
			return std::nullopt;
		}

		const LinkSummonRules rules
		{
				call.state,
				call.card_set,
				call.card_state_resolver,
				call.interpreter
		};
		return Boolean{rules.has_available_target(context.controller, state::CardRelation{required->value()})};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto can_normal_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CAN_NORMAL_SUMMON);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		const NormalSummonRules rules
		{
				call.state,
				call.card_state_resolver,
				context.controller
		};
		return Boolean{!rules.legal_material_sets(card->value()).empty()};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto can_synchro_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CAN_SYNCHRO_SUMMON);

		const auto* required = call.argument<Card>(0);
		if (!required)
		{
			return std::nullopt;
		}

		const SynchroSummonRules rules
		{
				call.state,
				call.card_set,
				call.card_state_resolver,
				call.interpreter
		};
		return Boolean{rules.has_available_target(context.controller, state::CardRelation{required->value()})};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto can_xyz_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CAN_XYZ_SUMMON);

		const XyzSummonRules rules
		{
				call.state,
				call.card_set,
				call.card_state_resolver,
				call.interpreter
		};
		return Boolean{rules.has_available_target(context.controller)};
	}

	auto meets_revive_limit(const Call& call, Context&) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::MEETS_REVIVE_LIMIT);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		return Boolean{call.card_state_resolver.get().effective_contains_kind(*card, domain::CardType::MONSTER) && satisfies_revive_limit(call.card_state_resolver, *card)};
	}

	auto grant_normal_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::GRANT_NORMAL_SUMMON);

		const auto* cards = call.argument<Group>(0);
		if (cards == nullptr)
		{
			return std::nullopt;
		}

		utility::EnumMask positions{domain::Position::FACE_UP_ATTACK};
		if (const auto* allowed = call.argument<EnumMask>(2))
		{
			positions = allowed->to<domain::Position>();
			if (positions.empty() || !positions.subtract(domain::normal_summon_positions).empty())
			{
				return std::nullopt;
			}
		}

		// 发动后候选可能全部离开手牌,此时正常结束本次处理
		if (context.mode == InvokeMode::DRY_RUN || cards->empty())
		{
			return Void{};
		}

		const auto* consume = call.argument<Boolean>(1);
		const auto* optional = call.argument<Boolean>(3);
		context.pending_actions.emplace_back(
			AdditionalNormalSummonRequestAction
			{
					.player = context.controller,
					.consume_turn_limit = consume && *consume,
					.optional = !optional || *optional,
					.positions = positions,
					.candidates = *cards,
			}
		);

		return Void{};
	}

	auto link_summon_after_resolution(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::LINK_SUMMON_AFTER_RESOLUTION);

		const auto* required = call.argument<Card>(0);
		if (!required || required->value() != context.source)
		{
			return std::nullopt;
		}

		if (context.mode != InvokeMode::DRY_RUN)
		{
			context.pending_actions.emplace_back(LinkSummonRequestAction{.player = context.controller});
		}

		return Void{};
	}

	auto synchro_summon_after_resolution(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SYNCHRO_SUMMON_AFTER_RESOLUTION);

		const auto* required = call.argument<Card>(0);
		if (!required || required->value() != context.source)
		{
			return std::nullopt;
		}

		context.pending_actions.emplace_back(
			SynchroSummonRequestAction
			{
					.player = context.controller
			}
		);
		return Void{};
	}

	auto xyz_summon_after_resolution(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::XYZ_SUMMON_AFTER_RESOLUTION);

		if (context.mode != InvokeMode::DRY_RUN)
		{
			context.pending_actions.emplace_back(XyzSummonRequestAction{.player = context.controller});
		}

		return Void{};
	}

	auto special_summon(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::SPECIAL_SUMMON);

		const auto* card = call.argument<Card>(0);
		const auto* method = call.argument<Integer>(1);
		const auto* positions = call.argument<EnumMask>(2);

		if (card == nullptr || method == nullptr || positions == nullptr)
		{
			co_return std::nullopt;
		}

		if (!call.card_state_resolver.get().effective_contains_kind(*card, domain::CardType::MONSTER))
		{
			co_return std::nullopt;
		}

		auto allowed = positions->to<domain::Position>();
		if (!allowed.subtract(domain::face_up_positions).empty())
		{
			co_return std::nullopt;
		}
		// 链接怪兽不能守备表示,即使卡片效果允许任选表侧表示
		if (allowed.contains(domain::Position::FACE_UP_DEFENSE) && call.card_state_resolver.get().effective_contains_subtype(*card, domain::CardSubtype::LINK))
		{
			allowed.remove_with(domain::Position::FACE_UP_DEFENSE);
		}
		if (allowed.empty())
		{
			co_return std::nullopt;
		}

		const auto method_value = static_cast<domain::SummonMethod>(static_cast<std::underlying_type_t<domain::SummonMethod>>(*method));
		const auto from = static_cast<const state::CardInstance&>(*card).placement();
		const auto source_zone = state::zone_of(*card);
		if (
			source_zone == domain::Zone::OVERLAY ||
			(
				!state::is_monster_zone(*card) &&
				!satisfies_revive_limit(call.card_state_resolver, *card)
			)
		)
		{
			co_return std::nullopt;
		}

		const auto candidates = available_main_monster_zones(call.state, context.controller);
		if (candidates.empty())
		{
			co_return std::nullopt;
		}

		// 干跑只检查落点和表示形式,两次选择都留到实际处理时
		if (context.mode == InvokeMode::DRY_RUN)
		{
			co_return Void{};
		}

		// 效果特招在结算到这一环时立刻落地(不另开连锁,也没有可被"无效召唤"的宣言窗口)
		// - 落地成功的事件进pending_events,由流程层在本条连锁结算完之后开新时点
		const auto location = co_await call.decisions.get().ask<MonsterLocationDecision>(
			{
					.player = context.controller,
					.card = *card,
					.candidates = candidates
			}
		);
		if (!location.has_value() || !std::ranges::contains(candidates, *location))
		{
			co_return std::nullopt;
		}

		auto position = *allowed.begin();
		if (allowed.size() > 1)
		{
			std::array<domain::Position, domain::face_up_positions.size()> choices{};
			std::ranges::copy(allowed, choices.begin());

			const auto options = std::span{choices}.first(allowed.size());
			const auto selected = co_await call.decisions.get().ask<MonsterPositionDecision>(
				{
						.player = context.controller,
						.card = *card,
						.candidates = options
				}
			);
			if (!selected || !std::ranges::contains(options, *selected))
			{
				co_return std::nullopt;
			}
			position = *selected;
		}

		state::Modify modify{call.state};

		modify.move_to_monster(
			modify.acquire(*card),
			context.controller,
			{domain::Reason::EFFECT},
			domain::MonsterPlacement{.column = std::get<domain::MonsterLocation>(*location).column, .position = position}
		);
		modify.set_summon_record(modify.acquire(*card), call.card_state_resolver.get().effective_subtypes(*card), context.controller, method_value, from, {});

		context.pending_events.emplace_back(domain::EventCode::SPECIAL_SUMMON_SUCCESS, *card);

		co_return Void{};
	}

	auto ritual_summon(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::RITUAL_SUMMON);

		const auto* position_value = call.argument<Integer>(0);
		if (position_value == nullptr)
		{
			co_return std::nullopt;
		}

		const auto position = static_cast<domain::Position>(static_cast<std::underlying_type_t<domain::Position>>(*position_value));
		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			co_return std::nullopt;
		}

		// 仪式怪兽:自己手牌、仪式怪兽、脚本含RitualProcedure
		auto monster_candidates = collect(call.state, {&context.controller, 1}, utility::EnumMask{domain::Zone::HAND});
		std::erase_if(
			monster_candidates.value(),
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				const auto code = card.get().code();
				LIBASSERT_DEBUG_ASSERT(code.has_value());
				if (!code.has_value())
				{
					// 里侧?
					return true;
				}

				if (
					!call.card_state_resolver.get().effective_contains_kind(card, domain::CardType::MONSTER) ||
					!call.card_state_resolver.get().effective_contains_subtype(card, domain::CardSubtype::RITUAL)
				)
				{
					return true;
				}

				const auto* script = call.card_set.get().find_script(*code);
				if (script == nullptr)
				{
					return true;
				}

				return std::ranges::none_of(
					script->summons,
					[](const dsl::SummonProcedure& summon) noexcept -> bool
					{
						return std::holds_alternative<dsl::RitualProcedure>(summon);
					}
				);
			}
		);

		if (call.expressions.get().size() > 1)
		{
			auto filtered = call.interpreter.get().filter(call.expressions.get()[1], monster_candidates, context);
			if (!filtered.has_value())
			{
				co_return std::nullopt;
			}

			monster_candidates = *std::move(filtered);
		}

		const auto selected_monster = co_await select(
			call.decisions,
			context.mode,
			{
					.player = context.controller,
					.kind = CardSelectionKind::ORDINARY,
					.min = 1,
					.max = 1,
					.candidates = monster_candidates
			}
		);
		if (!selected_monster.has_value() || selected_monster->empty())
		{
			co_return std::nullopt;
		}

		const auto& monster = selected_monster->begin()->get();
		const auto code = monster.code();
		LIBASSERT_DEBUG_ASSERT(code.has_value());
		if (!code.has_value())
		{
			// 里侧?
			co_return std::nullopt;
		}

		const auto* script = call.card_set.get().find_script(*code);
		if (script == nullptr)
		{
			co_return std::nullopt;
		}

		const auto* procedure = [&]() noexcept -> const dsl::RitualProcedure*
		{
			for (const auto& summon: script->summons)
			{
				if (const auto* ritual = std::get_if<dsl::RitualProcedure>(&summon);
					ritual != nullptr)
				{
					return ritual;
				}
			}
			return nullptr;
		}();
		if (procedure == nullptr)
		{
			co_return std::nullopt;
		}

		Context monster_context{monster.controller(), monster};
		const auto target = call.interpreter.get().evaluate(procedure->level, monster_context);
		if (!target.has_value())
		{
			co_return std::nullopt;
		}

		const auto* target_level = std::get_if<Integer>(&*target);
		if (target_level == nullptr || *target_level < 0)
		{
			co_return std::nullopt;
		}

		// 素材:自己手牌/场上表侧怪兽,排除仪式怪兽自身,再按 procedure 谓词过滤
		auto material_candidates = collect(
			call.state,
			{&context.controller, 1},
			utility::EnumMask{domain::Zone::HAND, domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER}
		);
		std::erase_if(
			material_candidates.value(),
			[&](const state::reference_slot_type card) noexcept -> bool
			{
				if (card == monster)
				{
					return true;
				}

				const auto* instance = &card.get();
				if (
					instance->controller() != context.controller ||
					!call.card_state_resolver.get().effective_monster_level(*instance).has_value()
				)
				{
					return true;
				}

				const auto zone = state::zone_of(card);
				if (zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER)
				{
					return false;
				}

				const auto field_info = domain::field_info_of(instance->placement());
				return
						!field_info.has_value() ||
						(
							field_info->position != domain::Position::FACE_UP_ATTACK &&
							field_info->position != domain::Position::FACE_UP_DEFENSE
						);
			}
		);

		auto filtered = call.interpreter.get().filter(procedure->material, material_candidates, monster_context);
		if (!filtered.has_value())
		{
			co_return std::nullopt;
		}

		const auto selected_materials = co_await select(
			call.decisions,
			context.mode,
			{
					.player = context.controller,
					.kind = CardSelectionKind::ORDINARY,
					.min = 1,
					.max = filtered->size(),
					.candidates = *filtered
			}
		);
		if (!selected_materials.has_value() || selected_materials->empty())
		{
			co_return std::nullopt;
		}

		std::uint64_t total_level{};
		for (const auto material: *selected_materials)
		{
			const auto level = call.card_state_resolver.get().effective_monster_level(material);
			if (!level.has_value())
			{
				co_return std::nullopt;
			}

			total_level += *level;
		}

		if (std::cmp_not_equal(total_level, target_level->value()))
		{
			co_return std::nullopt;
		}

		const auto candidates = available_main_monster_zones(call.state, context.controller);
		if (candidates.empty())
		{
			co_return std::nullopt;
		}

		// 干跑:有落点即可行,不消耗落点决策
		if (context.mode == InvokeMode::DRY_RUN)
		{
			co_return Void{};
		}

		const auto location = co_await call.decisions.get().ask<MonsterLocationDecision>(
			{
					.player = context.controller,
					.card = Card{monster},
					.candidates = candidates
			}
		);
		if (!location.has_value() || !std::ranges::contains(candidates, *location))
		{
			co_return std::nullopt;
		}

		state::Modify modify{call.state};

		const auto from = monster.placement();
		for (Movement movement{call.state, context.pending_events};
		     const auto material: *selected_materials)
		{
			movement.send_to_graveyard(material, {domain::Reason::RITUAL});
		}

		modify.move_to_monster(
			modify.acquire(monster),
			{domain::Reason::EFFECT},
			{.column = std::get<domain::MonsterLocation>(*location).column, .position = position}
		);
		modify.set_summon_record(
			modify.acquire(monster),
			call.card_state_resolver.get().effective_subtypes(monster),
			context.controller,
			domain::SummonMethod::RITUAL,
			from,
			{selected_materials->begin(), selected_materials->end()}
		);

		context.pending_events.emplace_back(domain::EventCode::SPECIAL_SUMMON_SUCCESS, monster);

		co_return Void{};
	}

	auto negate_summon(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_SUMMON);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		// 只无效本次宣言中的怪兽,后续破坏由卡片效果另行处理,离场不撤销无效事实
		const state::reference_slot_type target = *card;
		if (!context.event.has_value() || context.event->payload.sole_card() != &target.get())
		{
			return Void{};
		}

		if (context.mode == InvokeMode::EXECUTE)
		{
			if (const auto code = summon_negated_event(*context.event);
				code.has_value())
			{
				context.pending_events.emplace_back(*code, target);
			}
		}

		return Void{};
	}
}
