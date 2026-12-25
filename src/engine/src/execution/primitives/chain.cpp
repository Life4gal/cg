#include <cg/execution/handler.hpp>

#include <cg/state/zones.hpp>
#include <cg/execution/movement.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/content/card_set.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		[[nodiscard]] auto immune_to_effect(const state::reference_slot_type card, const utility::EnumMask<domain::Protection> protections, const Context& context) noexcept -> bool
		{
			return
					protections.contains(domain::Protection::UNAFFECTED_BY_ACTIVATED) ||
					protections.contains(domain::Protection::UNAFFECTED_BY_EFFECTS) ||
					(card != context.source && protections.contains(domain::Protection::IMMUNE_TO_OTHER_EFFECTS)) ||
					(card.get().controller() != context.controller && protections.contains(domain::Protection::UNAFFECTED_BY_OPPONENT));
		}

		// 同时破坏时先统一检查抗性,再移动并记录事件
		auto destroy_cards(const Call& call, const std::span<const state::reference_slot_type> cards, const domain::Reason reason, Context& context) noexcept -> void
		{
			// 细分原因也要检查对应的抗性。DESTROY 在本引擎中特指效果破坏
			const auto battle = reason == domain::Reason::BATTLE || reason == domain::Reason::BATTLE_DESTROY;
			const auto effect = reason == domain::Reason::EFFECT || reason == domain::Reason::DESTROY || reason == domain::Reason::SELF_EFFECT;
			utility::EnumMask reasons{reason};

			if (battle)
			{
				reasons = {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY};
			}
			else if (effect)
			{
				reasons = {reason, domain::Reason::EFFECT, domain::Reason::DESTROY};
			}

			state::reference_slots_type destroyed{};
			destroyed.reserve(cards.size());
			for (const auto card: cards)
			{
				if (const auto zone = state::zone_of(card);
					// 墓地/除外/超量素材区的卡牌无法被破坏
					zone == domain::Zone::GRAVEYARD ||
					zone == domain::Zone::BANISHED ||
					zone == domain::Zone::OVERLAY ||
					zone == domain::Zone::NOT_EXIST
				)
				{
					continue;
				}

				if (const auto protections = call.card_state_resolver.get().effective_protections(card);
					!protections.empty())
				{
					if (battle && protections.contains(domain::Protection::BATTLE))
					{
						continue;
					}
					if (effect && (protections.contains(domain::Protection::DESTROY) || immune_to_effect(card, protections, context)))
					{
						continue;
					}
				}

				if (!std::ranges::contains(destroyed, card))
				{
					destroyed.push_back(card);
				}
			}

			for (Movement movement{call.state, context.pending_events};
			     const auto card: destroyed)
			{
				movement.destroy(card, reasons);
			}
		}

		[[nodiscard]] auto can_negate_activation(
			const ChainLink& link,
			const dsl::Effect& effect,
			const CardStateResolver& resolver
		) noexcept -> bool
		{
			return
					!link.activation_negated() &&
					!effect.properties.contains(dsl::EffectProperty::CANNOT_NEGATE_ACTIVATION) &&
					(
						!link.source_relation().related() ||
						!resolver.effective_contains_protection(link.source(), domain::Protection::CANNOT_NEGATE_ACTIVATION)
					);
		}

		// 执行失败返回空值,无效未成功返回false,只有成功才能继续处理依赖无效的操作
		auto try_negate(const Call& call, const Context& context, const ChainLink::Flag flag) noexcept -> std::optional<bool>
		{
			auto* link = context.previous_link();
			if (link == nullptr)
			{
				return std::nullopt;
			}

			const auto* effect = call.card_set.get().find_effect(link->effect_ref());
			if (effect == nullptr)
			{
				return std::nullopt;
			}

			// 来源卡失去关联后仍可无效该环,不再读取移动后卡片的抗性
			if (
				context.mode == InvokeMode::DRY_RUN ||
				(
					link->source_relation().related() &&
					immune_to_effect(link->source(), call.card_state_resolver.get().effective_protections(link->source()), context)
				)
			)
			{
				return false;
			}

			switch (flag)
			{
				case ChainLink::Flag::ACTIVATION_NEGATED:
				{
					if (!can_negate_activation(*link, *effect, call.card_state_resolver))
					{
						return false;
					}

					link->negate_activation();
					return true;
				}
				case ChainLink::Flag::EFFECT_NEGATED:
				{
					if (link->effect_negated() || effect->properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT))
					{
						return false;
					}

					link->negate_effect();
					return true;
				}
				case ChainLink::Flag::MUTEX_INSERTED:
				default: // NOLINT(clang-diagnostic-covered-switch-default)
				{
					std::unreachable();
				}
			}
		}
	} // namespace

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto chain_activation_is_negatable(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CHAIN_ACTIVATION_IS_NEGATABLE);

		const auto* link = context.previous_link();
		if (!link)
		{
			return Boolean{false};
		}

		const auto* effect = call.card_set.get().find_effect(link->effect_ref());
		if (!effect)
		{
			return std::nullopt;
		}

		return Boolean{can_negate_activation(*link, *effect, call.card_state_resolver)};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto chain_exists([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CHAIN_EXISTS);

		return Boolean{context.has_linked_chain()};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto chain_is_card_activation(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CHAIN_IS_CARD_ACTIVATION);

		const auto* previous_link = context.previous_link();
		if (previous_link == nullptr)
		{
			return Boolean{false};
		}

		// 此原语检查直接连锁,即使更早有魔陷卡片发动也只看紧邻的一环
		const auto* effect = call.card_set.get().find_effect(previous_link->effect_ref());
		if (effect == nullptr)
		{
			return std::nullopt;
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect->body);
		if (activated == nullptr)
		{
			return Boolean{false};
		}

		return Boolean{std::holds_alternative<dsl::CardActivation>(activated->activation)};
	}

	auto destroy(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::DESTROY);

		const auto* cards = call.argument<Group>(0);
		const auto* reason = call.argument<Integer>(1);
		if (cards == nullptr || reason == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		const auto cause = static_cast<domain::Reason>(static_cast<std::underlying_type_t<domain::Reason>>(*reason));
		destroy_cards(call, *cards, cause, context);

		return Void{};
	}

	auto negate_activation(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_ACTIVATION);

		if (const auto negated = try_negate(call, context, ChainLink::Flag::ACTIVATION_NEGATED);
			!negated.has_value())
		{
			return std::nullopt;
		}

		return Void{};
	}

	auto negate_activation_and_destroy(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_ACTIVATION_AND_DESTROY);

		const auto negated = try_negate(call, context, ChainLink::Flag::ACTIVATION_NEGATED);
		if (!negated.has_value())
		{
			return std::nullopt;
		}

		if (const auto* link = context.previous_link();
			*negated && link->source_relation().related())
		{
			const auto source = link->source();
			destroy_cards(call, {&source, 1}, domain::Reason::EFFECT, context);
		}

		return Void{};
	}

	auto negate_effect(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_EFFECT);

		if (const auto negated = try_negate(call, context, ChainLink::Flag::EFFECT_NEGATED);
			!negated.has_value())
		{
			return std::nullopt;
		}

		return Void{};
	}

	auto negate_effect_and_destroy(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_EFFECT_AND_DESTROY);

		const auto negated = try_negate(call, context, ChainLink::Flag::EFFECT_NEGATED);
		if (!negated.has_value())
		{
			return std::nullopt;
		}

		if (const auto* link = context.previous_link();
			*negated && link->source_relation().related())
		{
			const auto source = link->source();
			destroy_cards(call, {&source, 1}, domain::Reason::EFFECT, context);
		}

		return Void{};
	}

	auto change_attack_target(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::CHANGE_ATTACK_TARGET);

		const auto* card = call.argument<Card>(0);
		if (card == nullptr)
		{
			return std::nullopt;
		}

		// 干跑:只确认参数成立,不产生动作
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		context.pending_actions.emplace_back(ChangeAttackTargetAction{.target = *card});

		return Void{};
	}

	auto negate_attack([[maybe_unused]] const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::NEGATE_ATTACK);

		// 干跑:不产生动作
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		context.pending_actions.emplace_back(NegateAttackAction{});

		return Void{};
	}
}
