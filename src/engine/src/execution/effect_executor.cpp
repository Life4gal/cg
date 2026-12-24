#include <cg/execution/effect_executor.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/scoped_value.hpp>
#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>

#include <libassert/assert.hpp>

namespace cg::execution
{
	auto EffectExecutor::matches(const dsl::TriggerSpec& spec, Context& context) const noexcept -> bool
	{
		if (!context.event.has_value())
		{
			return false;
		}

		if (!std::ranges::contains(spec.sources, context.event->source))
		{
			return false;
		}

		if (spec.condition.has_value())
		{
			const auto value = interpreter_.evaluate(*spec.condition, context);
			if (!value.has_value())
			{
				return false;
			}

			if (const auto condition = std::get_if<Boolean>(&*value);
				condition == nullptr || !static_cast<bool>(*condition))
			{
				return false;
			}
		}

		return true;
	}

	auto EffectExecutor::pay_and_target(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> Task<ActivationCheck>
	{
		if (!effect.cost.empty())
		{
			const auto first = context.pending_events.size();
			const auto mode = context.mode == InvokeMode::EXECUTE ? InvokeMode::PAY_COST : context.mode;
			utility::ScopedValue paying{context.mode, mode};
			const auto paid = co_await interpreter_.execute_statements(effect.cost, context);

			// 代价和效果共用本环的事件列表
			// 标出本次支付的记录,链后按建链顺序取出
			for (auto& event: std::span{context.pending_events}.subspan(first))
			{
				event.stage = PendingEvent::Stage::ACTIVATION;
			}

			if (!paid)
			{
				co_return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::CANNOT_ACTIVATE};
			}
		}

		if (!effect.target.empty() && !(co_await interpreter_.execute_statements(effect.target, context)))
		{
			co_return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::INVALID_TARGET};
		}

		co_return {.verdict = Feasibility::FEASIBLE, .reason = std::nullopt};
	}

	auto EffectExecutor::commit_link_task(Chain& chain, ChainLink link) const noexcept -> Task<ActivationCheck>
	{
		const auto* definition = card_set_.find_effect(link.effect_ref());
		const auto* effect = definition != nullptr ? std::get_if<dsl::ActivatedEffect>(&definition->body) : nullptr;
		if (effect == nullptr)
		{
			co_return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::INVALID_TARGET};
		}
		if (definition->usage.has_value() && !chain.allows_activation(link.source(), link.effect_ref(), *definition->usage))
		{
			co_return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::CANNOT_ACTIVATE};
		}

		auto& context = link.context();
		ActivationCheck activated;
		{
			utility::ScopedValue cursor{context.chain, std::optional{Context::ChainCursor{.chain = chain, .link_index = chain.size()}}};
			activated = co_await pay_and_target(*effect, context);
		}
		if (!activated.feasible())
		{
			co_return activated;
		}

		// 支付可能使来源离场
		// 使用建环时保存的关联,下一环立即可见已用次数
		chain.push_back(std::move(link));
		if (definition->usage.has_value() && !definition->usage->persistent_kinds().empty())
		{
			state::Modify modify{state_};
			modify.record_use(chain.back().source_relation(), chain.back().controller(), *definition);
		}

		co_return activated;
	}

	auto EffectExecutor::resolve_effect_task(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> Task<std::optional<Resolution>>
	{
		context.frame.resolve_targets();

		const auto result = co_await interpreter_.execute_statements(effect.effect, context);
		co_return result ? std::optional{result->resolution} : std::nullopt;
	}

	auto EffectExecutor::resolve_link_task(ChainLink& link) const noexcept -> Task<std::optional<Resolution>>
	{
		const state::Query query{state_};

		// 发动无效 → 不结算;效果无效 → 结算但什么也不做
		if (link.activation_negated() || link.effect_negated())
		{
			co_return Resolution{};
		}

		const auto* effect = card_set_.find_effect(link.effect_ref());
		const auto* activated = effect != nullptr ? std::get_if<dsl::ActivatedEffect>(&effect->body) : nullptr;
		if (activated == nullptr)
		{
			// 合法的空处理仍有 ActivatedEffect 定义,引用损坏交由流程层报告具体链环
			co_return std::nullopt;
		}

		// 重新入场后施加的无效不追溯到原来的链环
		if (
			link.source_relation().related() &&
			!effect->properties.contains(dsl::EffectProperty::CANNOT_NEGATE_EFFECT) && query.effects_negated(link.source())
		)
		{
			co_return Resolution{};
		}

		co_return co_await resolve_effect_task(*activated, link.context());
	}

	auto EffectExecutor::build_chain_task(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> Task<std::expected<void, domain::RejectReason>>
	{
		const state::Query query{state_};

		for (const auto& entry: triggered)
		{
			const auto instance = entry.instance.card();
			const auto code = instance.get().code();
			const auto& effect = entry.effect.get();
			const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);

			if (!code || activated == nullptr)
			{
				co_return std::unexpected{domain::RejectReason::INVALID_TARGET};
			}

			// 选择诱发顺序后,前一环支付的资源和使用的次数可能使后续效果无法发动
			if (!entry.instance.related() ||
			    (state::is_field_zone(instance) && state::is_face_down(instance)) ||
			    !query.can_use(instance, effect) || query.cannot_activate_effects(instance))
			{
				continue;
			}

			Context context{entry.controller, instance, entry.window};
			context.chain = {.chain = chain, .link_index = chain.size()};

			const auto check = can_activate(*activated, context);
			if (check.rejected())
			{
				continue;
			}
			if (!check.feasible())
			{
				co_return std::unexpected{domain::RejectReason::CANNOT_ACTIVATE};
			}

			ChainLink link{entry.controller, domain::EffectSpeed::NORMAL, instance, {.code = *code, .index = effect.index}, std::move(context)};
			if (const auto result = co_await commit_link_task(chain, link);
				!result.feasible())
			{
				co_return std::unexpected{result.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE)};
			}
		}
		co_return {};
	}

	EffectExecutor::EffectExecutor(state::State& state, std::mt19937_64& random, const DecisionDriver& decisions, content::CardSet cards) noexcept
		: state_{state},
		  card_set_{std::move(cards)},
		  decisions_{decisions},
		  interpreter_{state, random, decisions, card_set_, state_resolver_, disclosures_},
		  state_resolver_{interpreter_, state, card_set_} {}

	auto EffectExecutor::card_set() const noexcept -> const content::CardSet&
	{
		return card_set_;
	}

	auto EffectExecutor::state_resolver() const noexcept -> const CardStateResolver&
	{
		return state_resolver_;
	}

	auto EffectExecutor::interpreter() const noexcept -> const Interpreter&
	{
		return interpreter_;
	}

	auto EffectExecutor::take_disclosures() noexcept -> DisclosureList
	{
		return std::exchange(disclosures_, {});
	}

	auto EffectExecutor::collect_triggered(const std::span<const EventWindow> windows, const domain::Player turn_player) const noexcept -> TriggeredEffectList
	{
		const state::Query query{state_};

		TriggeredEffectList result{};
		for (const auto instance: query.instances())
		{
			const auto code = instance.get().code();
			LIBASSERT_DEBUG_ASSERT(code.has_value());
			if (!code.has_value())
			{
				// 里侧?
				continue;
			}

			const auto* script = card_set_.find_script(*code);
			if (script == nullptr)
			{
				continue;
			}

			const auto zone = state::zone_of(instance);

			// 卡组/额外卡组/超量素材中的卡不会发动效果
			if (
				zone == domain::Zone::DECK ||
				zone == domain::Zone::EXTRA_DECK ||
				zone == domain::Zone::OVERLAY ||
				zone == domain::Zone::NOT_EXIST
			)
			{
				continue;
			}

			// 不能发动效果:不收集(与"效果无效"是两回事:后者仍会触发,只是结算为空)
			if (query.cannot_activate_effects(instance.get()))
			{
				continue;
			}

			for (const auto& effect: script->effects)
			{
				const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);
				if (activated == nullptr)
				{
					continue;
				}

				const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
				if (trigger == nullptr)
				{
					continue;
				}

				// 次数已用完的效果不再触发(与主动发动走同一条次数规则)
				if (!query.can_use(instance, effect))
				{
					continue;
				}

				// 未声明区域 = 默认只在场上;声明了才允许别的区域(手牌/墓地等)
				const auto on_field = domain::field_zones.contains(zone);

				if (activated->activation_zones.empty() ? !on_field : !activated->activation_zones.contains(zone))
				{
					continue;
				}

				// 里侧的卡不能发动效果(翻转触发在翻面之后才收集)
				if (on_field && state::is_face_down(instance))
				{
					continue;
				}

				// 同批的多个事件只取首个匹配项
				// 不同批次保留各自的载荷,次数在实际入链时复查
				bool matched = false;
				for (const auto& window: windows)
				{
					if (!window.same_batch)
					{
						matched = false;
					}
					if (matched || (trigger->optional && trigger->spec.timing == dsl::TriggerTiming::WHEN && !window.current))
					{
						continue;
					}

					if (Context context{instance.get().controller(), instance, window};
						!matches(trigger->spec, context))
					{
						continue;
					}

					result.push_back(
						{
								.controller = instance.get().controller(),
								.optional = trigger->optional,
								.instance = state::CardRelation{instance},
								.effect = std::ref(effect),
								.window = window,
						}
					);
					matched = true;
				}
			}
		}

		// SEGOC按必发、选发分组,各自以回合玩家为先
		// 相同优先级保持收集顺序
		std::ranges::stable_sort(
			result,
			{},
			[turn_player](const TriggeredEffect& entry) noexcept
			{
				return std::pair{entry.optional, entry.controller != turn_player};
			}
		);

		return result;
	}

	auto EffectExecutor::collect_triggered(const EventWindow& window, const domain::Player turn_player) const noexcept -> TriggeredEffectList
	{
		return collect_triggered({&window, 1}, turn_player);
	}

	auto EffectExecutor::can_activate(const dsl::ActivatedEffect& effect, const Context& context) const noexcept -> ActivationCheck
	{
		// 判定保留发动前的局面,真实支付后重新收集对象
		auto scratch = context;
		scratch.mode = InvokeMode::DRY_RUN;

		if (const auto* activation = std::get_if<dsl::CardActivation>(&effect.activation);
			activation != nullptr && activation->timing.has_value())
		{
			const auto& timing = *activation->timing;
			if (!scratch.event || (!scratch.event->current && timing.timing == dsl::TriggerTiming::WHEN) || !matches(timing, scratch))
			{
				return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::WRONG_PHASE};
			}
		}

		// 结束阶段选发由玩家直接开链,此处检查期间和附加条件
		// 普通诱发以收集时的局面为准
		if (const auto* trigger = std::get_if<dsl::Trigger>(&effect.activation);
			trigger != nullptr && trigger->optional && scratch.event.has_value() &&
			scratch.event->source == dsl::TriggerSource{dsl::PeriodRef{domain::Phase::END}} && !matches(trigger->spec, scratch))
		{
			return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::WRONG_PHASE};
		}

		if (effect.condition.has_value())
		{
			const auto value = interpreter_.evaluate(*effect.condition, scratch);
			const auto* condition = value ? std::get_if<Boolean>(&*value) : nullptr;
			if (condition == nullptr)
			{
				return {.verdict = Feasibility::UNKNOWN, .reason = std::nullopt};
			}
			if (!*condition)
			{
				return {.verdict = Feasibility::INFEASIBLE, .reason = domain::RejectReason::CANNOT_ACTIVATE};
			}
		}

		// 大量响应候选只有条件,空代价和空对象无需创建执行帧
		if (effect.cost.empty() && effect.target.empty())
		{
			return {.verdict = Feasibility::FEASIBLE, .reason = std::nullopt};
		}

		return decisions_.get().run(pay_and_target(effect, scratch));
	}

	auto EffectExecutor::activate(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> bool
	{
		return can_activate(effect, context).feasible() && decisions_.get().run(pay_and_target(effect, context)).feasible();
	}

	auto EffectExecutor::commit_link(Chain& chain, ChainLink link) const noexcept -> ActivationCheck
	{
		return decisions_.get().run(commit_link_task(chain, std::move(link)));
	}

	auto EffectExecutor::resolve_effect(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>
	{
		return decisions_.get().run(resolve_effect_task(effect, context));
	}

	auto EffectExecutor::resolve(Chain& chain) const noexcept -> std::optional<Resolution>
	{
		chain.build();
		for (auto& link: chain | std::views::reverse)
		{
			if (const auto resolved = resolve_link(link);
				!resolved || !resolved->losers.empty())
			{
				finish_uses(chain, false);
				return resolved;
			}
		}

		finish_uses(chain, true);
		return Resolution{};
	}

	auto EffectExecutor::finish_uses(const Chain& chain, const bool completed) const noexcept -> void
	{
		state::Modify modify{state_};

		// 新环先确认,若来源在两次发动间翻里侧,旧环不能撤销新周期的使用
		for (const auto& link: chain | std::views::reverse)
		{
			const auto* definition = card_set_.find_effect(link.effect_ref());
			if (
				definition == nullptr ||
				!definition->usage.has_value() ||
				definition->usage->persistent_kinds().empty() ||
				definition->usage->verb == dsl::RestrictionVerb::USE
			)
			{
				continue;
			}

			const auto revoke = completed && (link.activation_negated() || (definition->usage->verb == dsl::RestrictionVerb::APPLY && link.effect_negated()));
			if (revoke || definition->usage->kind.contains(dsl::UsageKind::ONCE_PER_CARD))
			{
				modify.finish_use(modify.acquire(link.source()), link.controller(), *definition, revoke);
			}
		}
	}

	auto EffectExecutor::resolve_link(ChainLink& link) const noexcept -> std::optional<Resolution>
	{
		return decisions_.get().run(resolve_link_task(link));
	}

	auto EffectExecutor::execute(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>
	{
		if (!activate(effect, context))
		{
			return std::nullopt;
		}

		return resolve_effect(effect, context);
	}

	auto EffectExecutor::build_chain(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> std::expected<void, domain::RejectReason>
	{
		return decisions_.get().run(build_chain_task(chain, triggered));
	}
}
