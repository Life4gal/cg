#include <cg/flow/duel.hpp>

#include <algorithm>
#include <format>
#include <ranges>

#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/flow/normal_summon_procedure.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// 决策是否合法:索引在范围内、不重复;必发组必须全选
		[[nodiscard]] auto valid_selection(const execution::DecisionWait::indices_type& indices, const std::size_t size, const bool optional) noexcept -> bool
		{
			std::vector sorted{indices};
			std::ranges::sort(sorted);

			if (const auto [unique_end, last] = std::ranges::unique(sorted);
				unique_end != last)
			{
				// 重复索引
				return false;
			}

			if (std::ranges::any_of(
				indices,
				[size](const std::size_t index) noexcept -> bool
				{
					return index >= size;
				}
			))
			{
				return false;
			}

			return optional || indices.size() == size;
		}
	}

	auto Duel::ChainWindow::matches_hint(
		const std::span<const dsl::HintTiming> hints,
		const execution::EventWindowList& windows,
		const domain::Player turn_player
	) const noexcept -> bool
	{
		const auto player = priority.holder_player();


		for (const auto& hint: hints)
		{
			const auto matches_side = [&](const domain::Player actor) noexcept -> bool
			{
				return hint.sides.contains(actor == player ? domain::RelativePlayer::SELF : domain::RelativePlayer::OPPONENT);
			};

			if (
				chain.get().empty() &&
				exiting_phase &&
				hint.source == dsl::TriggerSource{dsl::PeriodRef{*exiting_phase}} &&
				matches_side(turn_player)
			)
			{
				return true;
			}

			for (const auto& window: windows)
			{
				if (!window.current || window.source != hint.source)
				{
					continue;
				}

				// 期间归回合玩家,当前支持的事件提示均为召唤成功,取召唤时的控制者
				auto actor = turn_player;
				if (std::holds_alternative<domain::EventCode>(window.source))
				{
					const auto* card = window.payload.sole_card();
					if (!card)
					{
						continue;
					}

					actor = card->summon_record().controller;
				}
				if (matches_side(actor))
				{
					return true;
				}
			}
		}

		return false;
	}

	auto Duel::chain_candidates() const noexcept -> ChainCandidates
	{
		const auto& response = *chain_window_;
		const auto player = response.priority.holder_player();
		const auto& resolver = executor_.state_resolver();
		const state::Query query{state_};

		ChainCandidates result{};
		result.has_hint = std::ranges::any_of(
			current_windows_,
			[](const execution::EventWindow& window) noexcept -> bool
			{
				return window.current && window.source == dsl::TriggerSource{domain::EventCode::ATTACK_DECLARED};
			}
		);
		const auto end_phase = can_start_end_phase_effect();

		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = executor_.card_set().find_script(*code);
			if (script == nullptr)
			{
				return;
			}

			for (const auto& effect: script->effects)
			{
				const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);
				if (activated == nullptr)
				{
					continue;
				}

				if (!end_phase && std::holds_alternative<dsl::Trigger>(activated->activation))
				{
					continue;
				}

				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				if (const auto activation = prepare_activation(card, ref))
				{
					result.choices.push_back({.source = card, .effect = ref, .speed = activation->speed});
					// 试判成功后,指定事件响应和阶段选发已绑定各自的事件
					result.has_hint =
							result.has_hint ||
							activation->context.event.has_value() ||
							response.matches_hint(activated->hint_timing, current_windows_, turn_.turn_player());
				}
			}
		};

		for (const auto card: query.collect_zones_card(player, domain::field_zones))
		{
			append(card);
		}

		// 手牌里的魔法(卡的发动)
		for (const auto card: query.collect_zone_card(player, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		if (end_phase)
		{
			for (const auto card: query.collect_zone_card(player, domain::Zone::GRAVEYARD))
			{
				append(card);
			}
		}

		return result;
	}

	auto Duel::append_chain_link(execution::Chain& chain, Activation& activation) noexcept -> execution::Task<result_type<>>
	{
		auto& [context, effect, speed] = activation;
		const auto source = context.source;

		// 盖放的魔陷发动时翻到表侧(结算/后续查询都靠表里判定)
		if (const auto zone = state::zone_of(source);
			domain::field_zones.contains(zone) && state::is_face_down(source))
		{
			state::Modify modify{state_};
			modify.face_up(modify.acquire(source), effect.code);
		}
		else if (zone == domain::Zone::HAND)
		{
			if (auto placed = co_await place_hand_spell(source);
				!placed)
			{
				co_return placed;
			}
		}

		execution::ChainLink link{context.controller, speed, source, effect, std::move(context)};
		if (const auto result = co_await executor_.commit_link_task(chain, link);
			!result.feasible())
		{
			co_return fail(result.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation failed");
		}

		co_return {};
	}

	auto Duel::run_chain_window(const ChainWindow window) noexcept -> execution::Task<result_type<>>
	{
		LIBASSERT_DEBUG_ASSERT(!chain_window_.has_value());
		utility::ScopedValue saved{chain_window_, std::optional{window}};

		auto& chain = chain_window_->chain.get();
		auto& priority = chain_window_->priority;

		result_type<> result{};
		while (!priority.both_passed() && chain.size() < execution::ChainResponseDecision::max_length)
		{
			const auto player = priority.holder_player();

			const auto [candidates, has_hint] = chain_candidates();
			// 空链且没有可发动的效果,无需让玩家确认放过
			if (chain.empty() && candidates.empty())
			{
				priority.pass();
				continue;
			}

			const auto chosen = co_await decisions_.ask<execution::ChainResponseDecision>(
				{
						.player = player,
						.length = static_cast<execution::ChainResponseDecision::size_type>(chain.size()),
						.speed = chain.empty() ? domain::EffectSpeed::NONE : chain.back().speed(),
						.has_hint = has_hint,
						.candidates = candidates,
				}
			);

			if (!chosen.has_value())
			{
				priority.pass();
				continue;
			}
			if (*chosen >= candidates.size())
			{
				result = fail(domain::RejectReason::INVALID_TARGET, "chain choice out of range");
				break;
			}

			const auto& choice = candidates[*chosen];
			auto activation = prepare_activation(choice.source, choice.effect);
			if (!activation)
			{
				result = std::unexpected{std::move(activation.error())};
				break;
			}

			result = co_await append_chain_link(chain, *activation);
			if (!result)
			{
				break;
			}

			// 发动者即当前持有者;优先权交给对方,对方成为新的发起者
			priority.transfer();
		}

		co_return result;
	}

	auto Duel::resolve_chain(const ChainWindow window) noexcept -> execution::Task<result_type<>>
	{
		// 连锁窗口 → 结算
		// 拒绝响应不会撤销已成立的发动
		// 先结算已有链环,再报告本次响应错误
		auto& chain = window.chain.get();
		auto response = co_await run_chain_window(window);
		if (chain.empty())
		{
			co_return response;
		}

		execution::EventWindowList windows{};
		if (auto settled = co_await settle_chain(chain, windows, response);
			!settled)
		{
			co_return settled;
		}

		if (auto next = co_await open_timing(windows, FreeChain::TURN_PLAYER);
			!next)
		{
			co_return next;
		}
		co_return response;
	}

	auto Duel::settle_chain(execution::Chain& resolving, execution::EventWindowList& windows, result_type<>& decision) noexcept -> execution::Task<result_type<>>
	{
		state::Modify modify{state_};

		resolving.build();

		// 只暂存连锁 1 已选定、需要等本条连锁结束才进行召唤的怪兽
		std::vector<NormalSummonChoice> after_chain{};

		// 逆序结算:效果体 → 确认胜负 → 待办动作 → 下一环
		result_type<> result{};
		for (auto& link: resolving | std::views::reverse)
		{
			const auto resolved = co_await executor_.resolve_link_task(link);
			if (!resolved.has_value())
			{
				// 本环执行失败时报告具体效果,已执行的语句和已支付的代价不会自动回滚
				const auto effect = link.effect_ref();
				result = fail(
					domain::RejectReason::RESOLUTION_FAILED,
					std::format("failed to resolve card {} effect {}", std::to_underlying(effect.code), effect.index)
				);
				break;
			}

			// 本环已决胜时,即使下一环能将卡放回卡组也不再结算
			// - 仅结束次数记账,跳过通常的连锁结束送墓和事件收集
			if (settle_losses(resolved->losers, resolved->reason) || settle_life_points())
			{
				windows.clear();
				break;
			}

			if (!link.context().pending_actions.empty())
			{
				co_await perform_pending_actions(link.context(), after_chain);
			}

			// 攻击中止后仍需结算整条连锁,后续链环不能恢复这次攻击
			if (pending_attack_ != nullptr && pending_attack_->interrupted(turn_.turn_player(), link.context().pending_events))
			{
				pending_attack_ = nullptr;
			}
		}

		const auto completed = result.has_value() && !outcome_.has_value();
		executor_.finish_uses(resolving, completed);

		if (!completed)
		{
			co_return result;
		}

		// 各链环结算产生的事件(动作已在环内落地,事件统一交给调用方开时点)
		windows.append_range(resolving.collect_event_windows() | std::views::as_rvalue);

		// 使用后的魔陷同批送墓,不截断最后一个效果的响应时点
		const auto cleanup = windows.size();
		for (const auto& link: resolving)
		{
			const auto card = link.source();

			if (!link.source_relation().related() || !state::is_backrow_zone(card) || !state::is_face_up(card))
			{
				continue;
			}

			// 仅卡片发动需要收尾
			// 场地、永续等卡片的发动被无效时也不能留场
			const auto* effect = executor_.card_set().find_effect(link.effect_ref());
			const auto* activated = effect != nullptr ? std::get_if<dsl::ActivatedEffect>(&effect->body) : nullptr;
			if (activated == nullptr || !std::holds_alternative<dsl::CardActivation>(activated->activation) ||
			    (!link.activation_negated() && !resolves_to_graveyard(card)))
			{
				continue;
			}

			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});

			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		windows.group_from(cleanup);

		// 连锁结束:本连锁寿命的脚本状态失效
		modify.clear_states(dsl::StateLifetime::UNTIL_CHAIN_END);
		modify.clear_lingerings(dsl::StateLifetime::UNTIL_CHAIN_END);

		// 连锁 1 引起的召唤在原魔陷送墓、连锁状态清理后才开放无效窗口
		// 召唤结果并入本次事件,由调用方统一收集诱发
		for (const auto& summon: after_chain)
		{
			const auto from = summon.card.get().placement();
			execution::PendingEventList events{};
			auto tributes = co_await place_additional_normal_summon(summon, events);
			if (!tributes)
			{
				continue;
			}

			windows.break_effect();
			windows.append_range(events | std::views::as_rvalue);
			if (summon.position == domain::Position::FACE_DOWN_DEFENSE)
			{
				continue;
			}

			const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
			SummonAttempt attempt
			{
					.card = summon.card,
					.method = method,
					.from = from,
					.materials = *std::move(tributes),
					.limit = std::nullopt
			};
			if (auto summoned = co_await resolve_summon(std::move(attempt), windows, decision);
				!summoned || outcome_.has_value())
			{
				co_return summoned;
			}
		}
		co_return {};
	}

	auto Duel::perform_pending_actions(execution::Context& context, std::vector<NormalSummonChoice>& after_chain) noexcept -> execution::Task<void>
	{
		for (const auto& action: context.pending_actions)
		{
			if (const auto* request = std::get_if<execution::AdditionalNormalSummonRequestAction>(&action))
			{
				if (request->consume_turn_limit && (request->player != turn_.turn_player() || turn_state_.normal_summoned))
				{
					continue;
				}

				const NormalSummonProcedure procedure{state_, executor_.state_resolver(), decisions_};
				const auto choice = co_await procedure.choose(*request);
				if (!choice)
				{
					continue;
				}
				if (!context.has_linked_chain())
				{
					after_chain.push_back(*choice);
					continue;
				}

				// 连锁2以上在前一环处理前完成召唤,成功事件留到整条连锁结束后收集诱发
				const auto card = choice->card;
				const auto from = card.get().placement();
				auto tributes = co_await place_additional_normal_summon(*choice, context.pending_events);
				if (!tributes || choice->position == domain::Position::FACE_DOWN_DEFENSE)
				{
					continue;
				}

				state::Modify modify{state_};
				const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
				modify.set_summon_record(modify.acquire(card), executor_.state_resolver().card_subtypes(card), choice->player, method, from, std::move(*tributes));
				context.pending_events.emplace_back(domain::EventCode::NORMAL_SUMMON_SUCCESS, card);
			}
			else if (const auto* change = std::get_if<execution::ChangeAttackTargetAction>(&action))
			{
				if (pending_attack_ != nullptr && state::is_monster_zone(change->target.get()))
				{
					pending_attack_->attack.target = change->target;
				}
			}
			else if (pending_attack_ != nullptr && std::holds_alternative<execution::NegateAttackAction>(action))
			{
				pending_attack_->attack.negated = true;
			}
		}
	}

	auto Duel::decide_trigger_order(execution::TriggeredEffectList triggered) const noexcept -> execution::Task<std::optional<execution::TriggeredEffectList>>
	{
		// 匹配事件的选发效果未必可以发动
		// 询问前试判,入链时仍要按前环支付后的局面复查
		// 结束阶段选发由持有优先权的玩家另开连锁,不参加本次排序
		std::erase_if(
			triggered,
			[this, end_phase = is_end_phase_window(current_windows_)](const execution::TriggeredEffect& entry) noexcept -> bool
			{
				if (!entry.optional)
				{
					return false;
				}
				if (end_phase)
				{
					return true;
				}

				const auto& effect = std::get<dsl::ActivatedEffect>(entry.effect.get().body);
				const execution::Context context{entry.controller, entry.instance.card(), entry.window};
				return executor_.can_activate(effect, context).rejected();
			}
		);

		// 收集时已按SEGOC稳定排序,每个连续分组只询问一次。所有组都选完后再开始支付。
		const auto same_group = [](const execution::TriggeredEffect& lhs, const execution::TriggeredEffect& rhs) noexcept -> bool
		{
			return lhs.optional == rhs.optional && lhs.controller == rhs.controller;
		};

		execution::TriggeredEffectList chosen{};
		chosen.reserve(triggered.size());
		for (const auto group: triggered | std::views::as_rvalue | std::views::chunk_by(same_group))
		{
			const auto& first = group.front();

			std::vector<execution::TriggerChoice> candidates{};
			candidates.reserve(group.size());
			for (const auto& entry: group)
			{
				candidates.push_back(
					{
							.controller = entry.controller,
							.source = {.card = entry.instance.card(), .index = entry.effect.get().index},
							.window = entry.window,
							.optional = entry.optional,
					}
				);
			}

			const auto indices = co_await decisions_.ask<execution::TriggerOrderDecision>({.player = first.controller, .optional = first.optional, .candidates = candidates});
			if (!valid_selection(indices, group.size(), first.optional))
			{
				co_return std::nullopt;
			}

			for (const auto index: indices)
			{
				chosen.push_back(std::move(group[static_cast<std::ptrdiff_t>(index)]));
			}
		}

		co_return chosen;
	}

	auto Duel::open_timing(const std::span<const execution::EventWindow> windows, const FreeChain free_chain) noexcept -> execution::Task<result_type<>>
	{
		if (outcome_.has_value())
		{
			co_return {};
		}

		// 判定"发动时点"要用当前窗口事件;嵌套时点结束后必须恢复
		utility::ScopedValue saved{current_windows_, execution::EventWindowList{windows.begin(), windows.end()}};

		// 本次输入失败时停止追加,已有链环及其后续事件仍须处理
		result_type<> decision{};
		auto mode = free_chain;
		for (std::size_t round = 0; round < max_timing_rounds; round += 1)
		{
			// 效果只改攻守等数值时没有事件,链后仍有快速效果机会
			const auto allow_free_chain = mode == FreeChain::TURN_PLAYER || mode == FreeChain::OPPONENT;
			if (current_windows_.empty() && !allow_free_chain)
			{
				co_return decision;
			}

			const auto turn_player = turn_.turn_player();
			auto triggered = current_windows_.empty() ? execution::TriggeredEffectList{} : executor_.collect_triggered(current_windows_, turn_player);

			execution::Chain chain{};
			result_type<> opened{};
			if (!triggered.empty())
			{
				const auto chosen = co_await decide_trigger_order(std::move(triggered));
				if (!chosen.has_value())
				{
					co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "trigger decision rejected");
				}

				if (const auto built = co_await executor_.build_chain_task(chain, *chosen);
					!built)
				{
					opened = fail(built.error(), "trigger activation failed");
				}
			}

			// 已有诱发入链时,从末环发动者的对方开始响应
			if (opened && !chain.empty())
			{
				opened = co_await run_chain_window(
					{
							.chain = chain,
							.priority = Priority{domain::opponent_of(chain.back().controller())},
							.exiting_phase = std::nullopt
					}
				);
			}
			else if (opened && allow_free_chain)
			{
				const auto holder = mode == FreeChain::OPPONENT ? domain::opponent_of(turn_player) : turn_player;
				opened = co_await run_chain_window(
					{
							.chain = chain,
							.priority = Priority{holder},
							.exiting_phase = std::nullopt
					}
				);
			}
			if (!opened && decision)
			{
				decision = std::move(opened);
			}
			if (chain.empty())
			{
				co_return decision;
			}

			execution::EventWindowList next{};
			if (auto settled = co_await settle_chain(chain, next, decision);
				!settled)
			{
				co_return settled;
			}

			if (outcome_.has_value())
			{
				co_return decision;
			}

			// 下一轮只响应结算产生的新事件
			current_windows_ = std::move(next);
			if (mode != FreeChain::NONE)
			{
				mode = FreeChain::TURN_PLAYER;
			}
		}

		co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "timing rounds exceeded");
	}
}
