#include <cg/flow/duel.hpp>

#include <algorithm>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

namespace cg::flow
{
	auto Duel::place_hand_spell(const state::reference_slot_type card) noexcept -> execution::Task<result_type<>>
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		if (executor_.state_resolver().origin_contains_subtype(card, domain::CardSubtype::FIELD))
		{
			modify.place(modify.acquire(card), domain::FieldSpellPlacement{.position = domain::Position::FACE_UP_ATTACK});
			co_return {};
		}

		const auto player = card.get().controller();
		const auto candidates = query.collect_spell_trap_empty_zone(player);
		if (candidates.empty())
		{
			co_return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
		}

		const auto location = co_await decisions_.ask<execution::SpellTrapLocationDecision>(
			{
					.player = player,
					.card = card,
					.candidates = candidates,
			}
		);
		if (!location)
		{
			co_return fail(domain::RejectReason::INVALID_TARGET, "invalid spell/trap location");
		}

		modify.place(modify.acquire(card), domain::SpellTrapPlacement{.column = location->column, .position = domain::Position::FACE_UP_ATTACK});
		co_return {};
	}

	auto Duel::resolves_to_graveyard(const state::reference_slot_type card) const noexcept -> bool
	{
		const auto& resolver = executor_.state_resolver();
		const auto subtypes = resolver.effective_subtypes(card);

		// 通常魔法/速攻魔法:使用后送墓;永续/装备/场地留场
		if (resolver.origin_is_kind(card, domain::CardType::SPELL))
		{
			constexpr utility::EnumMask one_shot
			{
					domain::CardSubtype::NORMAL,
					domain::CardSubtype::QUICK_PLAY,
			};

			return !subtypes.intersect(one_shot).empty();
		}

		// 陷阱:永续以外的(通常/反击)送墓
		if (resolver.origin_is_kind(card, domain::CardType::TRAP))
		{
			return !subtypes.contains(domain::CardSubtype::CONTINUOUS);
		}

		return false;
	}

	auto Duel::can_start_end_phase_effect() const noexcept -> bool
	{
		// 同在结束阶段的链后快速窗口、手牌调整都不能发动阶段选发效果
		return chain_window_.has_value() && chain_window_->chain.get().empty() && is_end_phase_window(current_windows_);
	}

	auto Duel::activate_task(Activation activation) noexcept -> execution::Task<result_type<>>
	{
		// 第一环
		execution::Chain chain{};
		if (auto opened = co_await append_chain_link(chain, activation);
			!opened)
		{
			co_return opened;
		}

		co_return co_await resolve_chain(
			{
					.chain = chain,
					.priority = Priority{domain::opponent_of(chain.back().controller())},
					.exiting_phase = std::nullopt
			}
		);
	}

	auto Duel::set_spell_trap_task(const state::reference_slot_type card, const domain::Placement placement) noexcept -> execution::Task<result_type<>>
	{
		state::Modify modify{state_};

		// 盖放也是一次移动:MoveProvenance记下回合与移动前位置(手牌)
		std::visit(
			utility::Overloaded
			{
					[&](const domain::SpellTrapPlacement p) noexcept -> void
					{
						modify.move_to_spell_trap(modify.acquire(card), {domain::Reason::SET}, p);
					},
					[&](const domain::FieldSpellPlacement p) noexcept -> void
					{
						modify.move_to_field_spell(modify.acquire(card), {domain::Reason::SET}, p);
					},
					[](const auto&) noexcept -> void {},
			},
			placement
		);

		// 盖放时点(与盖放怪兽的 MONSTER_SET 对称)
		const execution::EventWindow window{domain::EventCode::SPELL_TRAP_SET, card};
		co_return co_await open_timing({&window, 1}, FreeChain::TURN_PLAYER);
	}

	auto Duel::effect_speed(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> domain::EffectSpeed
	{
		const auto* definition = executor_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto& resolver = executor_.state_resolver();
		const auto origin_kind = resolver.origin_kind(source);
		const auto subtypes = resolver.effective_subtypes(source);

		return dsl::speed_of(origin_kind, subtypes, activated->activation);
	}

	auto Duel::prepare_activation(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> result_type<Activation>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		// 现在轮到谁发动:连锁窗口里由优先权决定,否则是回合玩家
		const auto actor = priority_holder().value_or(turn_.turn_player());
		execution::Context context{source.get().controller(), source};

		if (source.get().code() != effect.code)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect does not belong to this card");
		}

		if (source.get().controller() != actor)
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		const auto zone = state::zone_of(source);
		const auto from_hand = zone == domain::Zone::HAND;

		const auto* definition = executor_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect cannot be activated");
		}

		// 主动开链与响应分开检查,直接提交也不能在空闲时发动响应专用效果
		if (
			!chain_window_.has_value() &&
			!std::holds_alternative<dsl::CardActivation>(activated->activation) &&
			!std::holds_alternative<dsl::Ignition>(activated->activation)
		)
		{
			return fail(domain::RejectReason::WRONG_PHASE, "effect requires a response window");
		}

		const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
		if (trigger != nullptr)
		{
			// 普通诱发由 open_timing 排序建链,只有结束阶段选发可以在这里开链
			if (!trigger->optional || !can_start_end_phase_effect())
			{
				return fail(domain::RejectReason::WRONG_PHASE, "trigger requires a matching event");
			}
			context.event = current_windows_.front();
		}

		const auto graveyard_trigger = trigger != nullptr && activated->activation_zones.contains(domain::Zone::GRAVEYARD);
		if (const auto from_graveyard = zone == domain::Zone::GRAVEYARD && (activated->is_graveyard_ignition() || graveyard_trigger);
			!domain::field_zones.contains(zone) && !from_hand && !from_graveyard)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid activation zone for this effect");
		}

		const state::Query query{state_};

		// 不能发动效果
		if (query.cannot_activate_effects(source))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "effects cannot be activated");
		}

		// 持久次数由状态层判断,当前连锁只检查已成立的环
		if (
			!query.can_use(source.get(), *definition) ||
			(
				definition->usage.has_value() &&
				chain_window_.has_value() &&
				!chain_window_->chain.get().allows_activation(source, effect, *definition->usage)
			)
		)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "effect usage limit reached");
		}

		// 脚本声明的发动区域(空 = 不限制,按卡类型默认)
		if (!activated->activation_zones.empty() && !activated->activation_zones.contains(zone))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "effect cannot be activated in this zone");
		}

		// 盖放的魔陷必须先发动卡片,已表侧的魔陷只能发动效果
		const auto* card_activation = std::get_if<dsl::CardActivation>(&activated->activation);
		if (card_activation && !card_activation->phases.empty() && !card_activation->phases.contains(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "card activation outside allowed phases");
		}
		if (domain::backrow_zones.contains(zone) && state::is_face_down(source) != (card_activation != nullptr))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation mode does not match card position");
		}

		// 手牌发动:只有魔法卡的"卡的发动"
		if (from_hand)
		{
			if (!executor_.state_resolver().origin_is_kind(source, domain::CardType::SPELL))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "only spells can be activated from hand (set traps first)");
			}

			if (card_activation == nullptr)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "hand card requires a card activation");
			}

			// 自己回合才能从手牌发动魔法,是否能进入响应窗口由下方的咒文速度判定
			if (actor != turn_.turn_player())
			{
				return fail(domain::RejectReason::WRONG_PHASE, "hand activation requires your own turn");
			}

			// 场地魔法使用专用区域,暂不处理已有场地的替换
			const auto field_spell = executor_.state_resolver().origin_contains_subtype(source, domain::CardSubtype::FIELD);
			const auto available = query.count_zone_empty_card(actor, field_spell ? domain::Zone::FIELD_SPELL : domain::Zone::SPELL_TRAP);
			if (available == 0)
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}
		}
		else if (card_activation != nullptr && domain::backrow_zones.contains(zone) && query.set_this_turn(source))
		{
			// 盖放当回合的限制只适用于陷阱和速攻魔法
			const auto& resolver = executor_.state_resolver();
			if (resolver.origin_is_kind(source, domain::CardType::TRAP) || resolver.origin_contains_subtype(source, domain::CardSubtype::QUICK_PLAY))
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "trap or quick-play spell set this turn cannot be activated");
			}
		}

		// 里侧表示的怪兽不能发动效果(翻面之后才行;翻转触发的收集发生在翻面之后)
		if (!from_hand && domain::monster_zones.contains(zone) && state::is_face_down(source))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "face-down monster cannot activate its effects");
		}

		if (const auto* quick = std::get_if<dsl::Quick>(&activated->activation))
		{
			if (
				std::ranges::any_of(
					battle_destroyed_,
					[source](const state::CardRelation& relation) noexcept -> bool
					{
						return relation.card() == source && relation.related();
					}
				)
			)
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "battle-destroyed monster cannot activate quick effects");
			}

			if (const auto side = actor == turn_.turn_player() ? domain::RelativePlayer::SELF : domain::RelativePlayer::OPPONENT;
				(!quick->phases.empty() && !quick->phases.contains(turn_.phase())) ||
				(quick->turn_player && *quick->turn_player != side)
			)
			{
				return fail(domain::RejectReason::WRONG_PHASE, "quick effect outside its turn or phase");
			}
		}

		// 起动效果只能在自己回合的主要阶段发动
		if (std::holds_alternative<dsl::Ignition>(activated->activation) && (actor != turn_.turn_player() || !domain::is_main_phase(turn_.phase())))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "ignition effect requires your own main phase");
		}

		// 不在窗口里(主动发动)只允许主阶段;窗口内不限阶段
		if (!chain_window_.has_value() && !domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "activation requires main phase");
		}

		const auto speed = effect_speed(source, effect);

		// 反击陷阱和无效发动的效果仍需满足下方的连锁条件
		if (const auto& properties = definition->properties;
			battle_.is_in_damage_step() && speed != domain::EffectSpeed::COUNTER && !properties.contains(dsl::EffectProperty::ACTIVATION_NEGATE))
		{
			const auto step = battle_.damage_step();
			const auto before_calculation = step == domain::DamageStep::START || step == domain::DamageStep::BEFORE_CALCULATION;
			// 直接改变攻守只允许到伤害计算前,伤害计算时需另有说明
			const auto allowed = step == domain::DamageStep::PERFORM_CALCULATION
				                     ? properties.contains(dsl::EffectProperty::DAMAGE_CALCULATION)
				                     : properties.contains(dsl::EffectProperty::DAMAGE_STEP) || (before_calculation && properties.contains(dsl::EffectProperty::ATK_DEF_CHANGE));
			if (!allowed)
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "effect cannot be activated in this damage step");
			}
		}

		if (chain_window_.has_value())
		{
			auto& chain = chain_window_->chain.get();

			// 召唤之际只能以对应时点的效果起链,后续响应针对已发动的链环
			if (current_windows_.size() == 1 && summon_negated_event(current_windows_.front()).has_value())
			{
				const auto responds_to_event = card_activation != nullptr && card_activation->timing.has_value();
				if (chain.empty() != responds_to_event)
				{
					return fail(domain::RejectReason::WRONG_PHASE, "summon declaration can only be answered directly");
				}
			}

			// 阶段选发只能作为连锁1,其余响应仍要求快速效果
			if (trigger == nullptr && !domain::is_fast_effect(speed))
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "response window requires a fast effect");
			}

			if (!chain.empty() && speed < chain.back().speed())
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "spell speed too low to chain");
			}

			context.chain = execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()};
		}

		// 指定时点的卡片发动检查本轮事件。直接连锁条件通过游标读取链环,不依赖事件排列
		execution::ActivationCheck check{.verdict = execution::Feasibility::INFEASIBLE, .reason = domain::RejectReason::WRONG_PHASE};
		if (card_activation != nullptr && card_activation->timing.has_value())
		{
			for (const auto& window: current_windows_)
			{
				// 先按来源排除无关事件,避免复制其中的整组卡片
				if (!std::ranges::contains(card_activation->timing->sources, window.source))
				{
					continue;
				}

				context.event = window;
				const auto candidate = executor_.can_activate(*activated, context);
				if (candidate.feasible())
				{
					return Activation{.context = std::move(context), .effect = effect, .speed = speed};
				}

				if (candidate.reason != domain::RejectReason::WRONG_PHASE)
				{
					check = candidate;
				}
			}
		}
		else
		{
			check = executor_.can_activate(*activated, context);
		}

		// 判不出来(求值失败/缺实现)不等于"可用":拒绝,不把半截状态留给执行段
		if (check.verdict == execution::Feasibility::UNKNOWN)
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation check could not be evaluated");
		}

		if (check.rejected())
		{
			return fail(check.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation check failed");
		}

		return Activation{.context = std::move(context), .effect = effect, .speed = speed};
	}

	auto Duel::can_activate(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> result_type<>
	{
		return prepare_activation(source, effect).transform([](const Activation&) noexcept -> void {});
	}

	auto Duel::can_set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "set requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (state::zone_of(card) != domain::Zone::HAND)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "set requires a card in hand");
		}

		const auto& resolver = executor_.state_resolver();

		const auto is_spell = resolver.origin_is_kind(card, domain::CardType::SPELL);
		const auto is_trap = resolver.origin_is_kind(card, domain::CardType::TRAP);

		if (!is_spell && !is_trap)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only spells/traps can be set");
		}

		const state::Query query{state_};

		const auto* field_spell = std::get_if<domain::FieldSpellPlacement>(&placement);
		const auto* spell_trap = std::get_if<domain::SpellTrapPlacement>(&placement);

		if (
			domain::position_of(placement) != domain::Position::FACE_DOWN_DEFENSE ||
			(spell_trap && !std::ranges::contains(domain::field_columns, spell_trap->column))
		)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid set position");
		}

		if (field_spell != nullptr)
		{
			// 场地魔法只能盖在场地魔法区
			if (!resolver.effective_contains_subtype(card, domain::CardSubtype::FIELD))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "only field spells can be set in the field spell zone");
			}

			if (query.count_zone_card(turn_.turn_player(), domain::Zone::FIELD_SPELL) != 0)
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "field spell zone occupied");
			}

			return {};
		}

		if (spell_trap != nullptr)
		{
			if (resolver.effective_contains_subtype(card, domain::CardSubtype::FIELD))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "field spell must be set in the field spell zone");
			}

			if (!query.is_location_empty(turn_.turn_player(), domain::SpellTrapLocation{.column = spell_trap->column}))
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "spell/trap zone occupied");
			}

			return {};
		}

		return fail(domain::RejectReason::INVALID_TARGET, "invalid placement for set");
	}

	auto Duel::activate(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		auto activation = prepare_activation(source, effect);
		if (!activation)
		{
			return std::unexpected{std::move(activation.error())};
		}

		return decisions_.run(activate_task(*std::move(activation)));
	}

	auto Duel::set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) noexcept -> result_type<>
	{
		if (auto check = can_set_spell_trap(card, placement);
			!check)
		{
			return check;
		}

		return decisions_.run(set_spell_trap_task(card, placement));
	}
}
