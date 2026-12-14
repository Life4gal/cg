#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <set>
#include <sstream>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// 不能通过通常召唤出场的怪兽子类型(召唤手续另算)
		constexpr utility::EnumMask special_summon_only_subtypes
		{
				domain::CardSubtype::FUSION,
				domain::CardSubtype::RITUAL,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::LINK,
				domain::CardSubtype::TOKEN_MONSTER,
				domain::CardSubtype::TRAP_MONSTER,
		};

		[[nodiscard]] constexpr auto fail(const domain::RejectReason reason, std::string detail) -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = reason, .detail = std::move(detail)}};
		}

		// 决策是否合法:索引在范围内、不重复;必发组必须全选
		[[nodiscard]] auto valid_selection(const std::vector<std::size_t>& indices, const std::size_t size, const bool optional) noexcept -> bool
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
				[size](const std::size_t index) noexcept
				{
					return index >= size;
				}
			))
			{
				return false;
			}

			return optional || indices.size() == size;
		}

		// 从cards里取k个的全部组合(k很小:上级祭品最多2)
		[[nodiscard]] auto combinations(const state::reference_slots_type& cards, const std::size_t k) noexcept -> std::vector<state::reference_slots_type>
		{
			std::vector<state::reference_slots_type> result{};

			if (k == 0 || cards.size() < k)
			{
				return result;
			}

			std::vector mask(cards.size(), false);
			std::ranges::fill_n(mask.begin(), static_cast<std::ptrdiff_t>(k), true);

			do
			{
				state::reference_slots_type combo{};
				combo.reserve(k);

				for (std::size_t i = 0; i < mask.size(); ++i)
				{
					if (mask[i])
					{
						combo.push_back(cards[i]);
					}
				}

				result.push_back(std::move(combo));
			} while (std::ranges::prev_permutation(mask).found);

			return result;
		}

		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}
	}

	auto Duel::build_decks() noexcept -> void
	{
		state::Modify modify{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto code: config_.decks[std::to_underlying(player)])
			{
				auto& card = state_.create_card(player, code);
				handles_.assign(card);

				modify.move_to_deck_top(card, {domain::Reason::RULE});
			}

			modify.shuffle_deck(player, random_);
		}
	}

	auto Duel::draw_initial_hands() noexcept -> void
	{
		const state::Query query{state_};
		state::Modify modify{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			const auto peek_result = query.deck_peek(player, config_.hand_size);
			LIBASSERT_DEBUG_ASSERT(!peek_result.insufficient());

			const auto cards = modify.draw_cards(peek_result);
			std::ignore = cards;
		}
	}

	auto Duel::begin_turn() noexcept -> result_type<>
	{
		state::Modify modify{state_};

		const auto turn_id = turn_.turn_id();

		modify.set_turn_id(turn_id);
		turn_state_ = TurnState{};

		// 回合内标记(不可攻击/已攻击/形态变更/反转召唤/本回合出场)在回合边界清空
		modify.clear_turn_flags();

		return enter_draw_phase();
	}

	auto Duel::open_current_phase_window() noexcept -> result_type<>
	{
		const execution::EventWindow window{dsl::PeriodRef{turn_.phase()}};

		// 阶段时点:先处理该阶段触发的诱发效果
		if (auto opened = open_timing({&window, 1});
			!opened)
		{
			return opened;
		}

		// 阶段进入后的优先权窗口:回合玩家先,放过则交给对手;双方连续放过才继续推进
		// - 没有这个窗口时,对手在对手回合的准备/战斗/结束阶段发不出任何 2 速效果
		return run_priority_window(turn_.turn_player(), {&window, 1});
	}

	auto Duel::enter_draw_phase() noexcept -> result_type<>
	{
		// 先手第一回合不抽卡
		if (turn_.is_first_turn())
		{
			return {};
		}

		const state::Query query{state_};
		state::Modify modify{state_};

		const auto turn_player = turn_.turn_player();
		const auto peek_result = query.deck_peek(turn_player, 1);
		if (peek_result.insufficient())
		{
			settle_losses({turn_player}, domain::WinReason::DECK_OUT);

			return {};
		}

		auto cards = modify.draw_cards(peek_result);
		const auto amount = static_cast<execution::EventPayload::value_type>(cards.size());

		std::vector<execution::EventWindow> windows{};
		windows.emplace_back(dsl::PeriodRef{domain::Phase::DRAW});
		windows.emplace_back(domain::EventCode::CARD_DRAWN, std::move(cards), turn_player, amount);

		return open_timing(windows);
	}

	auto Duel::enforce_hand_limit() noexcept -> result_type<>
	{
		const auto player = turn_.turn_player();

		const state::Query query{state_};
		const auto hand = query.collect_zone_card(player, domain::Zone::HAND);

		if (hand.size() <= max_hand_count)
		{
			return {};
		}

		const auto excess = hand.size() - max_hand_count;
		const execution::Group candidates{hand};
		const auto chosen = selector_.get().select_cards(player, candidates, excess, excess);

		// 选择结果必须是手牌里的不重复实例;不合格直接拒绝,不替玩家猜
		const auto valid = chosen.size() == excess && std::ranges::all_of(
			                   chosen,
			                   [&](const state::reference_slot_type card) noexcept -> bool
			                   {
				                   return std::ranges::contains(hand, card) && std::ranges::count(chosen, card) == 1;
			                   }
		                   );

		if (!valid)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "hand limit discard selection rejected");
		}

		state::Modify modify{state_};

		execution::EventWindowList windows{};
		for (const auto card: chosen)
		{
			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::DISCARD, domain::Reason::RULE});

			windows.emplace_back(domain::EventCode::DISCARDED, card);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		return open_timing(windows);
	}

	auto Duel::normal_summon_checks(const state::reference_slot_type card, const domain::FieldColumn column) const noexcept -> result_type<>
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
			return fail(domain::RejectReason::WRONG_PHASE, "summon requires main phase");
		}

		if (turn_state_.normal_summoned)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "already normal summoned this turn");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (state::zone_of(card) != domain::Zone::HAND)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "summon requires a card in hand");
		}

		const auto& resolver = interpreter_.state_resolver();

		if (!resolver.origin_is_monster_card(card))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "not a monster");
		}

		if (const auto subtypes = resolver.card_subtypes(card);
			!subtypes.intersect(special_summon_only_subtypes).empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster cannot be normal summoned");
		}

		const state::Query query{state_};

		if (const domain::MonsterLocation location{.column = column};
			!query.is_location_empty(turn_.turn_player(), location))
		{
			return fail(domain::RejectReason::ZONE_OCCUPIED, "monster zone occupied");
		}

		return {};
	}

	auto Duel::tribute_source_of(const state::reference_slot_type card) const noexcept -> std::optional<domain::SummonMaterialSource>
	{
		const auto zone = state::zone_of(card);
		const auto controller = card.get().controller();

		if (zone == domain::Zone::MONSTER || zone == domain::Zone::EXTRA_MONSTER)
		{
			return controller == turn_.turn_player()
				       ? domain::SummonMaterialSource::FIELD
				       : domain::SummonMaterialSource::OPPONENT_FIELD;
		}

		if (zone == domain::Zone::HAND)
		{
			return domain::SummonMaterialSource::HAND;
		}

		if (zone == domain::Zone::GRAVEYARD)
		{
			return domain::SummonMaterialSource::GRAVEYARD;
		}

		return std::nullopt;
	}

	auto Duel::finish_negated_summon(const state::reference_slot_type card, const domain::EventCode negated) noexcept -> result_type<>
	{
		LIBASSERT_DEBUG_ASSERT(
			negated == domain::EventCode::NORMAL_SUMMON_NEGATED ||
			negated == domain::EventCode::SPECIAL_SUMMON_NEGATED ||
			negated == domain::EventCode::FLIP_SUMMON_NEGATED
		);

		// 召唤被无效:怪兽不算登场,直接送墓;召唤权已经消耗,不触发"召唤成功时"
		state::Modify modify{state_};
		modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});

		execution::EventWindowList windows{};
		windows.emplace_back(negated, card);
		windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);

		return open_timing(windows);
	}

	auto Duel::spell_activation_placement(const state::reference_slot_type card) const noexcept -> std::optional<domain::Placement>
	{
		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto player = turn_.turn_player();

		// 场地魔法:进场地魔法区(被占用时的顶替规则暂未实现)
		if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
		{
			if (query.count_zone_card(player, domain::Zone::FIELD_SPELL) != 0)
			{
				return std::nullopt;
			}

			return domain::Placement{domain::FieldSpellPlacement{.position = domain::Position::FACE_UP_ATTACK}};
		}

		// 其它魔法:第一个空的魔陷列
		// 列由引擎挑第一个空位,玩家选列等有卡真的依赖列时再做
		const auto empty = query.collect_spell_trap_empty_zone(player);
		if (empty.empty())
		{
			return std::nullopt;
		}

		return domain::Placement{domain::SpellTrapPlacement{.column = empty.front().column, .position = domain::Position::FACE_UP_ATTACK}};
	}

	auto Duel::resolves_to_graveyard(const state::reference_slot_type card) const noexcept -> bool
	{
		const auto& resolver = interpreter_.state_resolver();
		const auto subtypes = resolver.card_subtypes(card);

		// 通常魔法/速攻魔法:使用后送墓;永续/装备/场地留场
		if (resolver.origin_is_spell_card(card))
		{
			constexpr utility::EnumMask one_shot
			{
					domain::CardSubtype::NORMAL,
					domain::CardSubtype::QUICK_PLAY,
			};

			return !subtypes.intersect(one_shot).empty();
		}

		// 陷阱:永续以外的(通常/反击)送墓
		if (resolver.origin_is_trap_card(card))
		{
			return !subtypes.contains(domain::CardSubtype::CONTINUOUS);
		}

		return false;
	}

	auto Duel::activatable_effects(const domain::Player player) const noexcept -> std::vector<execution::ChainChoice>
	{
		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();

		std::vector<execution::ChainChoice> choices{};

		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = interpreter_.card_set().find_script(*code);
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

				// 主动发动:卡的发动/启动效果/诱发即时(Quick)
				const auto proactive = std::visit(
					utility::Overloaded
					{
							[](const dsl::CardActivation&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Ignition&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Quick&) noexcept -> bool
							{
								return true;
							},
							[](const auto&) noexcept -> bool
							{
								return false;
							},
					},
					activated->activation
				);

				if (!proactive)
				{
					continue;
				}

				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				choices.push_back(
					execution::ChainChoice
					{
							.source = card,
							.effect = ref,
							.speed = effect_speed(card, ref),
					}
				);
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

		return choices;
	}

	auto Duel::chain_candidates(const domain::Player player) const noexcept -> std::vector<execution::ChainChoice>
	{
		const auto effects = activatable_effects(player);
		return
				effects |
				std::views::filter(
					[this](const execution::ChainChoice& choice) noexcept -> bool
					{
						return can_activate(choice.source, choice.effect).has_value();
					}
				) |
				std::ranges::to<std::vector<execution::ChainChoice>>();
	}

	auto Duel::append_chain_link(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		// 要么卡牌是里侧表示,要么卡牌的code必须等于效果的code
		if (const auto code = source.get().code();
			code.has_value())
		{
			LIBASSERT_DEBUG_ASSERT(*code == effect.code);
		}

		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect cannot be activated");
		}

		// 盖放的魔陷发动时翻到表侧(结算/后续查询都靠表里判定)
		if (const auto zone = state::zone_of(source);
			domain::field_zones.contains(zone) && state::is_face_down(source))
		{
			state::Modify modify{state_};
			modify.face_up(modify.acquire(source), effect.code);
		}

		// 手牌发动的魔法:先落场
		if (state::zone_of(source) == domain::Zone::HAND)
		{
			const auto placement = spell_activation_placement(source);
			if (!placement.has_value())
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}

			state::Modify modify{state_};
			modify.place(modify.acquire(source), *placement);
		}

		execution::Context context{source.get().controller(), source};

		// 窗口里发动的效果要能读到该窗口的事件
		const auto window_event = std::ranges::find_if(
			current_windows_,
			[](const execution::EventWindow& window) noexcept -> bool
			{
				return !window.payload.cards.empty();
			}
		);

		if (window_event != current_windows_.end())
		{
			context.event = *window_event;
		}

		if (!interpreter_.activate(*activated, context))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation failed");
		}

		// 发动成功即记账;被无效时由 settle_chain 按 RestrictionVerb 撤回
		if (definition->usage.has_value())
		{
			state::Modify modify{state_};

			modify.record_use(modify.acquire(source), source.get().controller(), *definition);
		}

		chain_.push_back(
			execution::ChainLink
			{
					source.get().controller(),
					effect_speed(source, effect),
					source,
					effect,
					std::move(context),
			}
		);

		return {};
	}

	auto Duel::run_chain_window() noexcept -> result_type<>
	{
		const auto turn_player = turn_.turn_player();

		// 窗口还没开(诱发链的响应窗口):按最后一环的对方开窗;空链时回合玩家起手
		if (!priority_.has_value())
		{
			priority_.emplace(chain_.empty() ? turn_player : domain::opponent_of(chain_.back().controller()));
		}

		while (!priority_->both_passed() && chain_.size() < execution::ChainDecision::max_length)
		{
			const auto player = priority_->holder_player();

			const auto candidates = chain_candidates(player);

			const auto chosen = selector_.get().choose_chain(
				{
						.player = player,
						.length = static_cast<execution::ChainDecision::size_type>(chain_.empty() ? 0uz : chain_.size() - 1),
						.speed = chain_.empty() ? domain::EffectSpeed::NONE : chain_.back().speed(),
						.candidates = candidates,
				}
			);

			if (!chosen.has_value() || *chosen >= candidates.size())
			{
				priority_->pass();

				continue;
			}

			if (auto opened = append_chain_link(candidates[*chosen].source, candidates[*chosen].effect);
				!opened)
			{
				return opened;
			}

			// 发动者即当前持有者;优先权交给对方,对方成为新的发起者
			priority_->transfer();
		}

		return {};
	}

	auto Duel::run_priority_window(const domain::Player first, const std::span<const execution::EventWindow> windows) noexcept -> result_type<>
	{
		if (outcome_.has_value())
		{
			return {};
		}

		// 本窗口对应的时点事件:判定"发动时点"要用
		auto saved = std::exchange(current_windows_, execution::EventWindowList{windows.begin(), windows.end()});

		const auto result = [this, first]() noexcept -> result_type<>
		{
			// 空链起步:双方都可以主动发动快速效果(2速+),连续放过即关闭
			chain_.clear();
			priority_.emplace(first);

			const auto opened = run_chain_window();

			priority_.reset();

			if (!opened)
			{
				chain_.clear();

				return opened;
			}

			if (chain_.empty())
			{
				return {};
			}

			execution::EventWindowList ws{};
			const auto settled = settle_chain(ws);

			chain_.clear();

			if (!settled)
			{
				return settled;
			}

			return open_timing(ws);
		}();

		current_windows_ = std::move(saved);

		return result;
	}

	auto Duel::settle_chain(execution::EventWindowList& windows) noexcept -> result_type<>
	{
		state::Modify modify{state_};

		// 本条连锁搬到局部变量:结算中可能开嵌套窗口(嵌套连锁要用 chain_),不能动到这一条
		auto resolving = std::exchange(chain_, execution::Chain{});

		resolving.build();

		// 逆序结算:效果体 → 确认胜负 → 待办动作 → 下一环
		for (auto& link: resolving | std::views::reverse)
		{
			const auto resolved = interpreter_.resolve_link(link);
			if (!resolved.has_value())
			{
				// 本环执行失败时报告具体效果,已执行的语句和已支付的代价不会自动回滚
				const auto effect = link.effect_ref();
				return fail(
					domain::RejectReason::RESOLUTION_FAILED,
					std::format("failed to resolve card {} effect {}", std::to_underlying(effect.code), effect.index)
				);
			}

			// 本环已决胜时,即使下一环能将卡放回卡组也不再结算
			// - 直接返回以保留决胜时的场面,跳过通常的连锁结束送墓和事件收集
			if (settle_losses(resolved->losers, resolved->reason) || settle_life_points())
			{
				windows.clear();
				return {};
			}

			if (auto performed = perform_pending_actions(link.context().pending_actions, windows);
				!performed)
			{
				return performed;
			}

			// 追加召唤等动作可能在嵌套连锁中决胜,外层连锁也要在此停止
			if (outcome_.has_value())
			{
				windows.clear();
				return {};
			}
		}

		// 被无效的发动/适用:按 RestrictionVerb 决定是否撤回这次使用
		// - USE:使用过就算用过,不撤
		// - ACTIVATE:发动被无效 = 没发动过,撤
		// - APPLY:效果被无效/改动 = 没适用过,撤
		for (const auto& link: resolving)
		{
			const auto* definition = interpreter_.card_set().find_effect(link.effect_ref());
			if (definition == nullptr || !definition->usage.has_value())
			{
				continue;
			}

			const auto should_revoke = [&]() noexcept -> bool
			{
				switch (definition->usage->verb)
				{
					case dsl::RestrictionVerb::USE:
					{
						return false;
					}
					case dsl::RestrictionVerb::ACTIVATE:
					{
						return link.activation_negated();
					}
					case dsl::RestrictionVerb::APPLY:
					{
						return link.activation_negated() || link.effect_negated();
					}
				}

				return false;
			}();

			if (should_revoke)
			{
				modify.revoke_use(modify.acquire(link.source()), link.controller(), *definition);
			}
		}

		// 各链环结算产生的事件(动作已在环内落地,事件统一交给调用方开时点)
		windows.append_range(resolving.collect_event_windows() | std::views::as_rvalue);

		// 使用后的魔陷送墓(永续/装备/场地留场)
		for (const auto& link: resolving)
		{
			const auto card = link.source();

			if (!resolves_to_graveyard(card) || state::zone_of(card) == domain::Zone::GRAVEYARD)
			{
				continue;
			}

			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});

			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		// 连锁结束:本连锁寿命的脚本状态失效
		modify.clear_states(dsl::StateLifetime::UNTIL_CHAIN_END);
		modify.clear_lingerings(dsl::StateLifetime::UNTIL_CHAIN_END);

		return {};
	}

	auto Duel::perform_pending_actions(const std::span<const execution::PendingAction> actions, execution::EventWindowList& windows) noexcept -> result_type<>
	{
		for (const auto& action: actions)
		{
			auto performed = std::visit(
				utility::Overloaded
				{
						[&](const execution::AdditionalNormalSummonRequestAction& request) noexcept -> result_type<>
						{
							return perform_normal_summon_request(request, windows);
						},
						[&](const execution::NegateSummonAction& negate) noexcept -> result_type<>
						{
							// 只有当前时点确实是召唤宣言时,"无效召唤"才成立
							const auto summoning = std::ranges::any_of(
								current_windows_,
								[](const dsl::TriggerSource source) noexcept -> bool
								{
									const auto* event = std::get_if<domain::EventCode>(&source);

									// 不是事件
									if (event == nullptr)
									{
										return false;
									}

									// 不是召唤事件
									if (
										*event != domain::EventCode::NORMAL_SUMMON_DECLARED &&
										*event != domain::EventCode::FLIP_SUMMON_DECLARED &&
										*event != domain::EventCode::SPECIAL_SUMMON_DECLARED
									)
									{
										return false;
									}

									return true;
								},
								&execution::EventWindow::source
							);

							if (!summoning)
							{
								return {};
							}

							state::Modify modify{state_};
							modify.negate_summon(modify.acquire(negate.card));

							return {};
						},
						[&](const execution::ChangeAttackTargetAction& change) noexcept -> result_type<>
						{
							// 只对进行中的攻击生效;新对象必须是场上的怪兽(可以是自己的,这正是"攻击对象变更")
							if (!pending_attack_.has_value() || !state::is_monster_zone(change.target.get()))
							{
								return {};
							}

							pending_attack_->target = change.target;

							return {};
						},
						[&](const execution::NegateAttackAction&) noexcept -> result_type<>
						{
							// 只对进行中的攻击生效
							if (!pending_attack_.has_value())
							{
								return {};
							}

							pending_attack_->negated = true;

							return {};
						},
				},
				action
			);

			if (!performed || outcome_.has_value())
			{
				return performed;
			}
		}

		return {};
	}

	auto Duel::perform_normal_summon_request(const execution::AdditionalNormalSummonRequestAction& request, execution::EventWindowList& windows) noexcept -> result_type<>
	{
		const auto& resolver = interpreter_.state_resolver();
		const state::Query query{state_};

		// 候选:还在手牌、属于该玩家、可通常召唤、且不需要祭品的怪兽
		// (上级召唤/额外卡组召唤等暂不在授予范围内)
		execution::Group candidates{};

		for (const auto card: request.candidates)
		{
			if (state::zone_of(card) != domain::Zone::HAND)
			{
				continue;
			}

			if (card.get().controller() != request.player)
			{
				continue;
			}

			if (!resolver.origin_is_monster_card(card))
			{
				continue;
			}

			if (const auto subtypes = resolver.card_subtypes(card);
				!subtypes.intersect(special_summon_only_subtypes).empty())
			{
				continue;
			}

			if (resolver.origin_level(card) >= 5)
			{
				continue;
			}

			candidates.push_back(card);
		}

		if (candidates.empty())
		{
			return {};
		}

		// 可以召唤,也可以不召唤
		const auto selected = selector_.get().select_cards(request.player, candidates, 0, 1);
		if (selected.empty())
		{
			return {};
		}

		const auto card = *selected.begin();
		const auto zones = query.collect_monster_empty_zone(request.player);
		if (zones.empty())
		{
			return {};
		}

		const auto from = card.get().placement();
		const auto subtypes = resolver.card_subtypes(card);

		state::Modify modify{state_};

		modify.place(modify.acquire(card), request.player, domain::MonsterPlacement{.column = zones.front().column, .position = domain::Position::FACE_UP_ATTACK});
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			request.player,
			domain::SummonMethod::NORMAL,
			from,
			{}
		);

		// 占不占本回合的召唤权由效果决定
		if (request.consume_turn_limit)
		{
			turn_state_.normal_summoned = true;
		}

		// 宣言 → 之际(可被无效) → 成功
		// - 效果授予的通召同样是"召唤",可以被神之宣告一类无效
		const execution::EventWindow declared{domain::EventCode::NORMAL_SUMMON_DECLARED, card};
		if (auto opened = open_timing({&declared, 1});
			!opened)
		{
			return opened;
		}

		if (auto opened = run_priority_window(domain::opponent_of(turn_.turn_player()), {&declared, 1});
			!opened)
		{
			return opened;
		}

		if (card.get().summon_negated())
		{
			return finish_negated_summon(card, domain::EventCode::NORMAL_SUMMON_NEGATED);
		}

		const execution::EventWindow success{domain::EventCode::NORMAL_SUMMON_SUCCESS, card};
		if (auto opened = open_timing({&success, 1});
			!opened)
		{
			return opened;
		}

		// 召唤成功的响应窗口:回合玩家先,放过后对方可以发动快速效果
		return run_priority_window(turn_.turn_player(), {&success, 1});
	}

	auto Duel::attack_checks(const state::reference_slot_type attacker) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (turn_.phase() != domain::Phase::BATTLE)
		{
			return fail(domain::RejectReason::WRONG_PHASE, "attack requires battle phase");
		}

		if (attacker.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (!state::is_face_up_attack(attacker))
		{
			return fail(domain::RejectReason::WRONG_POSITION, "attacker must be face-up attack");
		}

		if (attacker.get().has_attacked() || attacker.get().cannot_attack())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster attacked or cannot attack this turn");
		}

		return {};
	}

	auto Duel::resolve_attack(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> result_type<>
	{
		state::Modify modify{state_};
		state::Query query{state_};

		modify.mark_attacked(modify.acquire(attacker));

		pending_attack_ =
		{
				.declared_target = target,
				.target = target,
				.opponent_monsters = query.count_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones),
		};

		// 攻击宣言时点
		const execution::EventWindow declared{domain::EventCode::ATTACK_DECLARED, attacker};
		if (auto opened = open_timing({&declared, 1});
			!opened)
		{
			pending_attack_.reset();

			return opened;
		}

		// 宣言的响应窗口:对方先获得优先权(可在此无效攻击 / 变更对象 / 破坏对象)
		if (auto opened = run_priority_window(domain::opponent_of(turn_.turn_player()), {&declared, 1});
			!opened)
		{
			pending_attack_.reset();

			return opened;
		}

		// 被无效:攻击不发生(宣言本身已经作出,攻方本回合不能再攻击)
		if (outcome_.has_value() || pending_attack_->negated)
		{
			pending_attack_.reset();

			return {};
		}

		// 攻击怪兽在宣言窗口里离场:攻击不成立(不进入战斗步骤)
		if (!domain::monster_zones.contains(state::zone_of(attacker)))
		{
			pending_attack_.reset();

			return {};
		}

		// 卷回:对象失效或对方怪兽数量变化时重新确认
		const auto proceed = replay_attack(attacker);
		const auto actual = pending_attack_->target;

		pending_attack_.reset();

		// 攻方取消这次攻击
		if (!proceed)
		{
			return {};
		}

		return resolve_battle(attacker, actual);
	}

	auto Duel::replay_attack(const state::reference_slot_type attacker) noexcept -> bool
	{
		// 效果把攻击对象改过了:直接按新对象打,不再重选
		if (pending_attack_->target != pending_attack_->declared_target)
		{
			return true;
		}

		state::Query query{state_};

		const auto opponents = query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones);
		const auto target = pending_attack_->target;

		// 规则:宣言后到伤害步骤前,对方场上怪兽数量发生变化 → 卷回(攻方重新选择)
		const auto count_changed = opponents.size() != pending_attack_->opponent_monsters;

		if (!count_changed)
		{
			if (target.has_value())
			{
				if (std::ranges::contains(opponents, *target))
				{
					return true;
				}
			}
			else
			{
				if (opponents.empty())
				{
					return true;
				}

				if (interpreter_.state_resolver().can_attack_directly(attacker))
				{
					return true;
				}
			}
		}

		// 卷回:对方空场直接变成直接攻击
		if (opponents.empty())
		{
			pending_attack_->target = std::nullopt;

			return true;
		}

		// 重问攻方:选新对象;不选 = 取消
		const execution::Group candidates{opponents};
		const auto chosen = selector_.get().select_cards(attacker.get().controller(), candidates, 0, 1);

		if (chosen.empty())
		{
			return false;
		}

		const auto picked = *chosen.begin();
		if (!std::ranges::contains(opponents, picked))
		{
			return false;
		}

		pending_attack_->target = picked;

		return true;
	}

	auto Duel::resolve_battle(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> result_type<>
	{
		battle_ = {};

		// 战斗步骤:开始 -> 战斗 -> 伤害 -> 结束,每段各开时点
		while (true)
		{
			const auto step = battle_.battle_step();

			if (step == domain::BattleStep::DAMAGE)
			{
				if (auto resolved = resolve_damage_steps(attacker, target);
					!resolved)
				{
					return resolved;
				}
			}
			else
			{
				const execution::EventWindow window{dsl::PeriodRef{step}, attacker};

				if (auto opened = open_timing({&window, 1});
					!opened)
				{
					return opened;
				}
			}

			if (outcome_.has_value() || !battle_.advance_battle_step())
			{
				return {};
			}
		}
	}

	auto Duel::resolve_damage_steps(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> result_type<>
	{
		while (true)
		{
			const auto step = battle_.damage_step();

			std::vector<execution::EventWindow> windows{};

			// 里侧守备在伤害计算时翻面;翻面本身也进同一时点
			if (step == domain::DamageStep::PERFORM_CALCULATION && target.has_value() && state::is_face_down(target->get()))
			{
				state::Modify modify{state_};

				if (modify.change_position(modify.acquire(*target), domain::Position::FACE_UP_DEFENSE))
				{
					windows.emplace_back(domain::EventCode::FLIP, *target);
				}
			}

			const execution::EventWindow period{dsl::PeriodRef{step}, attacker};
			windows.emplace_back(period);

			if (auto opened = open_timing(windows);
				!opened)
			{
				return opened;
			}

			// 伤害步骤内也开优先权窗口:双方可以发动 2 速以上效果(是否允许由属性决定)
			if (auto opened = run_priority_window(turn_.turn_player(), {&period, 1});
				!opened || outcome_.has_value())
			{
				return opened;
			}

			if (step == domain::DamageStep::PERFORM_CALCULATION)
			{
				// 伤害计算只结算战斗伤害;破坏留到"计算后"
				execution::EventWindowList aftermath{};
				apply_battle_damage(attacker, target, aftermath);

				if (settle_life_points())
				{
					return {};
				}

				if (auto opened = open_timing(aftermath);
					!opened)
				{
					return opened;
				}
			}

			// 计算后窗口里怪兽仍在场上;窗口之后再破坏与送墓
			if (step == domain::DamageStep::AFTER_CALCULATION)
			{
				execution::EventWindowList destroyed{};
				apply_battle_destruction(attacker, target, destroyed);

				if (auto opened = open_timing(destroyed);
					!opened)
				{
					return opened;
				}
			}

			if (outcome_.has_value() || !battle_.advance_damage_step())
			{
				return {};
			}
		}
	}

	auto Duel::apply_battle_damage(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target, execution::EventWindowList& windows) noexcept -> void
	{
		// 攻击怪兽已经不在了(伤害计算前被除去):这一战不产生伤害
		if (!domain::monster_zones.contains(state::zone_of(attacker)))
		{
			return;
		}

		state::Modify modify{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto attacker_controller = attacker.get().controller();

		const auto battle_damage = [&](const domain::Player player, const std::underlying_type_t<domain::AttackDefense> damage) noexcept -> void
		{
			// 0伤害不算"受到战斗伤害"
			if (damage <= 0)
			{
				return;
			}

			modify.change_life_points(player, -damage);

			windows.emplace_back(domain::EventCode::BATTLE_DAMAGE, attacker, player, damage);
		};

		const auto attacker_attack = resolver.attack(attacker);

		// 直接攻击:攻击力为 0 时不产生战斗伤害
		if (!target.has_value())
		{
			battle_damage(domain::opponent_of(attacker_controller), attacker_attack);

			return;
		}

		const auto& defender = target->get();
		const auto defender_in_attack = state::is_attack(defender);
		const auto defender_value = defender_in_attack ? resolver.attack(defender) : resolver.defense(defender);

		// 攻击力低:攻击方受差值伤害(守备表示也一样:这就是"撞墙")
		if (attacker_attack < defender_value)
		{
			battle_damage(attacker_controller, defender_value - attacker_attack);

			return;
		}

		// 攻击力高:只有攻击表示的对象才产生战斗伤害(守备表示没有贯通)
		if (attacker_attack > defender_value && defender_in_attack)
		{
			battle_damage(defender.controller(), attacker_attack - defender_value);
		}
	}

	auto Duel::apply_battle_destruction(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target, execution::EventWindowList& windows) noexcept -> void
	{
		// 直接攻击不破坏任何怪兽
		if (!target.has_value())
		{
			return;
		}

		state::Modify modify{state_};

		const auto& resolver = interpreter_.state_resolver();

		const auto destroy = [&](const state::reference_slot_type card) noexcept -> void
		{
			// 已经不在场的卡不再破坏(伤害计算窗口里可能被除去)
			if (!domain::monster_zones.contains(state::zone_of(card)))
			{
				return;
			}

			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY});

			windows.emplace_back(domain::EventCode::BATTLE_DESTROYED, card);
			windows.emplace_back(domain::EventCode::DESTROYED, card);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		};

		const auto& defender = target->get();
		const auto defender_in_attack = state::is_attack(defender);
		const auto attacker_attack = resolver.attack(attacker.get());
		const auto defender_value = defender_in_attack ? resolver.attack(defender) : resolver.defense(defender);

		if (attacker_attack > defender_value)
		{
			destroy(*target);

			return;
		}

		if (attacker_attack < defender_value)
		{
			// 守备表示:只有攻击方受伤,双方都不破坏
			if (defender_in_attack)
			{
				destroy(attacker);
			}

			return;
		}

		// 攻击力相同:攻击表示同归于尽;0 攻打 0 守/攻都不破坏;守备表示无变化
		if (defender_in_attack && attacker_attack != 0)
		{
			destroy(*target);
			destroy(attacker);
		}
	}

	auto Duel::decide_trigger_order(const execution::TriggeredEffectList& triggered, const domain::Player turn_player) const noexcept -> std::optional<execution::TriggeredEffectList>
	{
		// SEGOC:必发优先;同组内回合玩家优先
		const auto opponent = domain::opponent_of(turn_player);

		execution::TriggeredEffectList chosen{};

		for (const auto optional: {false, true})
		{
			for (const auto player: {turn_player, opponent})
			{
				const auto group =
						triggered |
						std::views::filter(
							[optional, player](const execution::TriggeredEffect& entry) noexcept -> bool
							{
								return entry.trigger.get().optional == optional && entry.controller == player;
							}
						) |
						std::ranges::to<execution::TriggeredEffectList>();

				const auto selected = choose_trigger_group(group, player, optional);
				if (!selected.has_value())
				{
					return std::nullopt;
				}

				chosen.insert(chosen.end(), selected->begin(), selected->end());
			}
		}

		return chosen;
	}

	auto Duel::choose_trigger_group(const execution::TriggeredEffectList& group, const domain::Player player, const bool optional) const noexcept -> std::optional<execution::TriggeredEffectList>
	{
		if (group.empty())
		{
			return execution::TriggeredEffectList{};
		}

		const auto candidates =
				group |
				std::views::transform(
					[optional](const execution::TriggeredEffect& entry) noexcept -> execution::TriggerChoice
					{
						return
						{
								.controller = entry.controller,
								.source = {.card = entry.instance, .index = entry.effect.get().index},
								.window = entry.window,
								.optional = optional,
						};
					}
				) |
				std::ranges::to<std::vector<execution::TriggerChoice>>();

		const execution::TriggerDecision decision{.player = player, .optional = optional, .candidates = candidates};

		const auto indices = selector_.get().choose_triggers(decision);
		if (!valid_selection(indices, group.size(), optional))
		{
			return std::nullopt;
		}

		return
				indices |
				std::views::transform(
					[&](const std::size_t index) noexcept -> execution::TriggeredEffect
					{
						return group[index];
					}
				) |
				std::ranges::to<execution::TriggeredEffectList>();
	}

	auto Duel::open_timing(const std::span<const execution::EventWindow> windows) noexcept -> result_type<>
	{
		if (outcome_.has_value())
		{
			return {};
		}

		const state::Query query{state_};

		// 判定"发动时点"要用当前窗口事件;嵌套时点结束后必须恢复
		auto saved = std::exchange(current_windows_, execution::EventWindowList{windows.begin(), windows.end()});

		const auto result = [this, &query, windows]() noexcept -> result_type<>
		{
			execution::EventWindowList pending{windows.begin(), windows.end()};

			for (std::size_t round = 0; round < max_timing_rounds; round += 1)
			{
				if (pending.empty())
				{
					return {};
				}

				const auto turn_player = turn_.turn_player();
				auto triggered = interpreter_.collect_triggered(pending, turn_player);

				// 盖放当回合的魔陷不能发动:诱发路径与主动发共用同一条件
				std::erase_if(
					triggered,
					[this, &query](const execution::TriggeredEffect& entry) noexcept -> bool
					{
						const auto zone = state::zone_of(entry.instance);
						const auto anchored = zone == domain::Zone::SPELL_TRAP || zone == domain::Zone::FIELD_SPELL;

						return anchored && state::is_face_down(entry.instance.get()) && query.set_this_turn(entry.instance);
					}
				);

				if (triggered.empty())
				{
					return {};
				}

				const auto chosen = decide_trigger_order(triggered, turn_player);
				if (!chosen.has_value())
				{
					return fail(domain::RejectReason::CANNOT_ACTIVATE, "trigger decision rejected");
				}

				chain_ = interpreter_.build_chain(*chosen);
				if (chain_.empty())
				{
					return {};
				}

				// 诱发链建好即记账:诱发发动与主动发动走同一条次数规则
				// (撤回仍由 settle_chain 按 RestrictionVerb 处理)
				for (const auto& link: chain_)
				{
					const auto* definition = interpreter_.card_set().find_effect(link.effect_ref());
					if (definition == nullptr || !definition->usage.has_value())
					{
						continue;
					}

					state::Modify modify{state_};
					modify.record_use(modify.acquire(link.source()), link.controller(), *definition);
				}

				// 诱发链同样开响应窗口:对手可以连锁 2/3 速效果(如反击陷阱)
				if (auto opened = run_chain_window();
					!opened)
				{
					chain_.clear();

					return opened;
				}

				priority_.reset();

				execution::EventWindowList next{};
				if (auto settled = settle_chain(next);
					!settled)
				{
					chain_.clear();

					return settled;
				}

				chain_.clear();

				if (outcome_.has_value())
				{
					return {};
				}

				pending = std::move(next);
			}

			return fail(domain::RejectReason::CANNOT_ACTIVATE, "timing rounds exceeded");
		}();

		current_windows_ = std::move(saved);

		return result;
	}

	auto Duel::settle_life_points() noexcept -> bool
	{
		const state::Query query{state_};

		return settle_losses(query.players_without_life_points(), domain::WinReason::LIFE_POINTS);
	}

	auto Duel::settle_losses(const utility::EnumMask<domain::Player> losers, const domain::WinReason reason) noexcept -> bool
	{
		if (losers.empty())
		{
			return false;
		}

		std::optional<domain::Player> winner{};
		if (losers.size() == 1)
		{
			winner = domain::opponent_of(*losers.begin());
		}

		outcome_ = Outcome{.winner = winner, .reason = reason};

		return true;
	}

	auto Duel::record_check(CatalogEntry& entry, const result_type<>& check) noexcept -> void
	{
		entry.available = check.has_value();

		if (!check.has_value())
		{
			entry.reason = check.error().reason;
		}
	}

	auto Duel::catalog_handle_of(const state::reference_slot_type card) const noexcept -> std::optional<Handle>
	{
		const auto handle = handles_.handle_of(card);
		LIBASSERT_DEBUG_ASSERT(handle.has_value());

		return handle;
	}

	auto Duel::priority_holder() const noexcept -> std::optional<domain::Player>
	{
		return priority_.has_value() ? std::optional{priority_->holder_player()} : std::nullopt;
	}

	auto Duel::expand_advance_phase() const noexcept -> CatalogEntries
	{
		CatalogEntries entries{};

		CatalogEntry entry{.action = AdvancePhaseAction{}, .available = false, .reason = std::nullopt};
		record_check(entry, can_advance_phase());

		entries.push_back(std::move(entry));

		return entries;
	}

	auto Duel::expand_summon_like(const bool setting) const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto own_monsters = query.collect_zones_card(turn_.turn_player(), domain::monster_zones);
		const auto enemy_monsters = query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones);

		CatalogEntries entries{};
		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::HAND))
		{
			// 非怪兽手牌没有落点可枚举
			if (!resolver.origin_is_monster_card(card))
			{
				continue;
			}

			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
			{
				continue;
			}

			// 每种召唤要求给出各自的祭品候选池
			for (const auto requirement: normal_summon_requirements(card))
			{
				state::reference_slots_type pool{};

				if (requirement.sources.contains(domain::SummonMaterialSource::FIELD))
				{
					pool.append_range(own_monsters);
				}

				if (requirement.sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD))
				{
					pool.append_range(enemy_monsters);
				}

				// 手牌/墓地的祭品暂不枚举(规则少见),需要时再把对应区域加入候选池
				if (requirement.tributes > pool.size())
				{
					continue;
				}

				const auto material_sets =
						requirement.tributes == 0
							? std::vector<state::reference_slots_type>{state::reference_slots_type{}}
							: combinations(pool, requirement.tributes);

				for (const auto& materials: material_sets)
				{
					std::vector<Handle> tributes{};
					tributes.reserve(materials.size());

					for (const auto material: materials)
					{
						const auto material_handle = catalog_handle_of(material);
						if (!material_handle.has_value())
						{
							tributes.clear();
							break;
						}

						tributes.push_back(*material_handle);
					}

					// 有未登记实例(不该发生):这一组跳过
					if (tributes.size() != materials.size())
					{
						continue;
					}

					for (const auto column: domain::field_columns)
					{
						// 召唤与盖放共用同一套可用性,只差落点形态
						const auto duplicated = std::ranges::any_of(
							entries,
							[&](const CatalogEntry& existing) noexcept -> bool
							{
								return std::visit(
									[&]<typename Action>(const Action& action) noexcept -> bool //
									{
										if constexpr (std::is_same_v<Action, NormalSummonAction> || std::is_same_v<Action, SetSummonAction>)
										{
											return action.card == handle && action.column == column && action.tributes == tributes;
										}
										else
										{
											return false;
										}
									},
									existing.action
								);
							}
						);

						if (duplicated)
						{
							continue;
						}

						CatalogEntry entry
						{
								.action = setting
									          ? CatalogActionPayload{SetSummonAction{.card = *handle, .column = column, .tributes = tributes}}
									          : CatalogActionPayload{NormalSummonAction{.card = *handle, .column = column, .tributes = tributes}},
								.available = false,
								.reason = std::nullopt,
						};

						record_check(
							entry,
							materials.empty()
								? can_normal_summon(card, column)
								: can_tribute_summon(card, column, materials)
						);

						entries.push_back(std::move(entry));
					}
				}
			}
		}

		return entries;
	}

	auto Duel::expand_normal_summon() const noexcept -> CatalogEntries
	{
		return expand_summon_like(false);
	}

	auto Duel::expand_set_summon() const noexcept -> CatalogEntries
	{
		return expand_summon_like(true);
	}

	auto Duel::expand_declare_attack() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto attacker: query.collect_zones_card(turn_.turn_player(), domain::monster_zones))
		{
			// 表侧攻击以外不能宣言攻击
			if (!state::is_face_up_attack(attacker))
			{
				continue;
			}

			const auto handle = catalog_handle_of(attacker);
			if (!handle.has_value())
			{
				continue;
			}

			// 直接攻击:对方空场,或该怪兽可以直接攻击
			{
				CatalogEntry entry
				{
						.action = DeclareAttackAction{.attacker = *handle, .target = std::nullopt},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_declare_direct_attack(attacker));

				entries.push_back(std::move(entry));
			}

			// 可以攻击的怪兽(默认对方场上;效果可扩宽到自己的怪兽)
			for (const auto target: query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones))
			{
				const auto target_handle = catalog_handle_of(target);
				if (!target_handle.has_value())
				{
					continue;
				}

				CatalogEntry entry
				{
						.action = DeclareAttackAction{.attacker = *handle, .target = target_handle},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_declare_attack(attacker, target));

				entries.push_back(std::move(entry));
			}
		}

		return entries;
	}

	auto Duel::expand_activate() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		// 连锁窗口里由优先权决定谁在发动,否则是回合玩家
		const auto actor = priority_holder().value_or(turn_.turn_player());

		CatalogEntries entries{};
		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = interpreter_.card_set().find_script(*code);
			if (script == nullptr)
			{
				return;
			}

			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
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

				// 只有主动发动(卡的发动/启动效果)进目录;诱发效果等时点
				const auto proactive = std::visit(
					utility::Overloaded
					{
							[](const dsl::CardActivation&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Ignition&) noexcept -> bool
							{
								return true;
							},
							[](const auto&) noexcept -> bool
							{
								return false;
							},
					},
					activated->activation
				);

				if (!proactive)
				{
					continue;
				}

				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				CatalogEntry entry
				{
						.action = ActivateAction{.card = *handle, .effect = ref},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_activate(card, ref));

				entries.push_back(std::move(entry));
			}
		};

		// 场上四区
		for (const auto card: query.collect_zones_card(actor, domain::field_zones))
		{
			append(card);
		}

		// 手牌里的魔法也可以直接发动
		const auto& resolver = interpreter_.state_resolver();

		for (const auto card: query.collect_zone_card(actor, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		return entries;
	}

	auto Duel::expand_set_spell_trap() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto empty_columns = query.collect_spell_trap_empty_zone(turn_.turn_player());
		const auto field_zone_empty = query.count_zone_card(turn_.turn_player(), domain::Zone::FIELD_SPELL) == 0;

		CatalogEntries entries{};
		const auto append = [&](const state::reference_slot_type card, const domain::Placement placement) noexcept -> void
		{
			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
			{
				return;
			}

			CatalogEntry entry
			{
					.action = SetSpellTrapAction{.card = *handle, .placement = placement},
					.available = false,
					.reason = std::nullopt,
			};

			record_check(entry, can_set_spell_trap(card, placement));

			entries.push_back(std::move(entry));
		};

		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::HAND))
		{
			const auto is_spell = resolver.origin_is_spell_card(card);
			const auto is_trap = resolver.origin_is_trap_card(card);

			if (!is_spell && !is_trap)
			{
				continue;
			}

			// 场地魔法盖在场地魔法区,其余盖在魔陷列
			if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
			{
				if (field_zone_empty)
				{
					append(card, domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE});
				}

				continue;
			}

			for (const auto column: empty_columns)
			{
				append(card, domain::SpellTrapPlacement{.column = column.column, .position = domain::Position::FACE_DOWN_DEFENSE});
			}
		}

		return entries;
	}

	auto Duel::expand_change_position() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto card: query.collect_zones_card(turn_.turn_player(), domain::monster_zones))
		{
			for (const auto position: {domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE})
			{
				const auto handle = handles_.handle_of(card);
				if (!handle.has_value())
				{
					continue;
				}

				CatalogEntry entry{.action = ChangePositionAction{.card = *handle, .position = position}, .available = false, .reason = std::nullopt};
				record_check(entry, can_change_position(card, position));

				entries.push_back(std::move(entry));
			}
		}

		return entries;
	}

	auto Duel::expand_flip_summon() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::MONSTER))
		{
			const auto handle = handles_.handle_of(card);
			if (!handle.has_value())
			{
				continue;
			}

			CatalogEntry entry{.action = FlipSummonAction{.card = *handle}, .available = false, .reason = std::nullopt};
			record_check(entry, can_flip_summon(card));

			entries.push_back(std::move(entry));
		}

		return entries;
	}

	Duel::Duel(content::CardSet cards, execution::Selector& selector, DuelConfig config)
		: config_{std::move(config)},
		  initialized_{false},
		  turn_{config_.first},
		  state_{},
		  random_{config_.seed},
		  selector_{selector},
		  interpreter_{state_, random_, selector_},
		  handles_{},
		  turn_state_{},
		  outcome_{std::nullopt}
	{
		interpreter_.set_card_set(std::move(cards));
	}

	auto Duel::initialize() noexcept -> result_type<>
	{
		if (initialized_)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "duel already initialized");
		}

		build_decks();
		draw_initial_hands();

		state::Modify modify{state_};

		modify.set_life_points(domain::Player::FIRST, config_.life_points);
		modify.set_life_points(domain::Player::SECOND, config_.life_points);

		initialized_ = true;

		return begin_turn();
	}

	auto Duel::initialized() const noexcept -> bool
	{
		return initialized_;
	}

	auto Duel::state() const noexcept -> const state::State&
	{
		return state_;
	}

	auto Duel::handles() const noexcept -> const HandleTable&
	{
		return handles_;
	}

	auto Duel::turn() const noexcept -> const Turn&
	{
		return turn_;
	}

	auto Duel::outcome() const noexcept -> const std::optional<Outcome>&
	{
		return outcome_;
	}

	auto Duel::projection(const domain::Player viewer) const noexcept -> Projection
	{
		std::ignore = viewer;

		const state::Query query{state_};

		Projection projection
		{
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.counts = {},
				.visible = {},
				.hash = 14695981039346656037ull,
		};

		constexpr std::array tracked_zones
		{
				domain::Zone::DECK,
				domain::Zone::EXTRA_DECK,
				domain::Zone::HAND,
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
				domain::Zone::GRAVEYARD,
				domain::Zone::BANISHED,
		};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto zone: tracked_zones)
			{
				projection.counts.emplace_back(
					Projection::ZoneCount
					{
							.player = player,
							.zone = zone,
							.count = query.count_zone_card(player, zone),
					}
				);
			}
		}

		// 场上可见卡:位置公开(卡密是否公开由viewer决定,最小切片不区分)
		constexpr utility::EnumMask field_zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		for (const auto card: query.collect_zones_card(field_zones))
		{
			const auto& instance = card.get();

			// 未登记的实例不该存在(创建与恢复都为每张实例分配handle);出现即内部错误
			const auto handle = handles_.handle_of(card);
			LIBASSERT_DEBUG_ASSERT(handle.has_value());
			if (!handle.has_value())
			{
				continue;
			}

			projection.visible.emplace_back(
				Projection::VisibleCard
				{
						.handle = *handle,
						.zone = state::zone_of(instance),
						.controller = instance.controller(),
						.column = domain::column_of(instance.placement()),
						.position = domain::position_of(instance.placement()),
				}
			);
		}

		// 指纹:可见卡按handle排序后再混入,保证与遍历顺序无关
		std::ranges::sort(projection.visible, {}, &Projection::VisibleCard::handle);

		auto hash = projection.hash;
		hash = mix(hash, std::to_underlying(projection.turn_id));
		hash = mix(hash, std::to_underlying(projection.turn_player));
		hash = mix(hash, std::to_underlying(projection.phase));

		for (const auto& count: projection.counts)
		{
			hash = mix(hash, std::to_underlying(count.player));
			hash = mix(hash, std::to_underlying(count.zone));
			hash = mix(hash, static_cast<std::uint64_t>(count.count));
		}

		for (const auto& card: projection.visible)
		{
			hash = mix(hash, static_cast<std::uint64_t>(card.handle.raw()));
			hash = mix(hash, std::to_underlying(card.zone));
			hash = mix(hash, std::to_underlying(card.controller));
			hash = mix(hash, static_cast<std::uint64_t>(card.column.has_value() ? std::to_underlying(*card.column) + 1 : 0));
			hash = mix(hash, static_cast<std::uint64_t>(card.position.has_value() ? std::to_underlying(*card.position) + 1 : 0));
		}

		projection.hash = hash;

		return projection;
	}

	auto Duel::hash() const noexcept -> std::uint64_t
	{
		constexpr std::uint64_t prime = 1099511628211ull;

		auto result = state_.hash();

		const auto mix = [&result](const std::uint64_t value) noexcept -> void
		{
			result ^= value;
			result *= prime;
		};

		// 卡牌身份用Handle:快照恢复后逐值不变,不会因为实例地址变化而假性失步
		const auto mix_card = [this, &mix](const std::optional<state::reference_slot_type>& card) noexcept -> void
		{
			const auto handle = card.has_value() ? handles_.handle_of(*card) : std::nullopt;

			mix(handle.has_value() ? static_cast<std::uint64_t>(handle->raw()) + 1 : 0);
		};

		// ---- 回合与阶段 ----
		mix(static_cast<std::uint64_t>(turn_.turn_id()));
		mix(static_cast<std::uint64_t>(turn_.turn_player()));
		mix(static_cast<std::uint64_t>(turn_.phase()));
		mix(turn_state_.normal_summoned ? 1ull : 0ull);

		// ---- 战斗步骤 ----
		mix(static_cast<std::uint64_t>(battle_.battle_step()));
		mix(static_cast<std::uint64_t>(battle_.is_in_damage_step() ? battle_.damage_step() : domain::DamageStep::START));

		// ---- 连锁 ----
		mix(static_cast<std::uint64_t>(chain_.size()));
		for (const auto& link: chain_)
		{
			mix(static_cast<std::uint64_t>(link.controller()));
			mix(static_cast<std::uint64_t>(link.speed()));
			mix(static_cast<std::uint64_t>(link.effect_ref().code));
			mix(static_cast<std::uint64_t>(link.effect_ref().index));
			mix(link.activation_negated() ? 1ull : 0ull);
			mix(link.effect_negated() ? 1ull : 0ull);
			mix_card(std::optional{link.source()});
		}

		// ---- 优先权窗口 ----
		mix(priority_.has_value() ? 1ull : 0ull);
		if (priority_.has_value())
		{
			mix(static_cast<std::uint64_t>(priority_->holder_player()));
			mix(static_cast<std::uint64_t>(priority_->holder()));
			mix(priority_->both_passed() ? 1ull : 0ull);
		}

		// ---- 进行中的攻击 ----
		mix(pending_attack_.has_value() ? 1ull : 0ull);
		if (pending_attack_.has_value())
		{
			mix_card(pending_attack_->declared_target);
			mix_card(pending_attack_->target);
			mix(static_cast<std::uint64_t>(pending_attack_->opponent_monsters));
			mix(pending_attack_->negated ? 1ull : 0ull);
		}

		// ---- 当前窗口事件 ----
		mix(static_cast<std::uint64_t>(current_windows_.size()));
		for (const auto& window: current_windows_)
		{
			mix(window.payload.player.has_value() ? static_cast<std::uint64_t>(*window.payload.player) + 1 : 0);
			mix(window.payload.amount.has_value() ? static_cast<std::uint64_t>(*window.payload.amount) : 0);
			mix(window.payload.cards.size());
			for (const auto card: window.payload.cards)
			{
				mix_card(card);
			}
		}

		// ---- 胜负 ----
		mix(outcome_.has_value() ? 1ull : 0ull);
		if (outcome_.has_value())
		{
			mix(outcome_->winner.has_value() ? static_cast<std::uint64_t>(*outcome_->winner) + 1 : 0);
			mix(static_cast<std::uint64_t>(outcome_->reason));
		}

		return result;
	}

	auto Duel::chain() const noexcept -> const execution::Chain&
	{
		return chain_;
	}

	auto Duel::effect_speed(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> domain::EffectSpeed
	{
		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto& resolver = interpreter_.state_resolver();
		const auto origin_kind = resolver.origin_kind(source);
		const auto subtypes = resolver.card_subtypes(source);

		return dsl::speed_of(origin_kind, subtypes, activated->activation);
	}

	auto Duel::normal_summon_requirements(const state::reference_slot_type card) const noexcept -> std::vector<NormalSummonRequirement>
	{
		const auto& resolver = interpreter_.state_resolver();

		// 规则基线:原本等级(5-6一只,7以上两只),祭品来自自己场上
		const auto level = resolver.origin_level(card);

		std::size_t baseline = 0;
		if (level >= 7)
		{
			baseline = 2;
		}
		else if (level >= 5)
		{
			baseline = 1;
		}

		constexpr utility::EnumMask baseline_sources{domain::SummonMaterialSource::FIELD};

		// 效果放宽:这张卡脚本里的normal_summon_permission
		// - 给了 tributes = 多一种祭品数;只给 sources = 拓宽所有要求的来源
		std::vector tributes{baseline};
		auto sources = baseline_sources;

		const auto collect = [&](const dsl::NormalSummonPermission& permission) noexcept -> void
		{
			sources.unite_with(permission.sources);

			if (!permission.tributes.has_value())
			{
				return;
			}

			if (const auto count = static_cast<std::size_t>(*permission.tributes);
				!std::ranges::contains(tributes, count))
			{
				tributes.push_back(count);
			}
		};

		const auto code = card.get().code();
		const auto* script = code.has_value() ? interpreter_.card_set().find_script(*code) : nullptr;

		if (script != nullptr)
		{
			for (const auto& effect: script->effects)
			{
				const auto* permission = std::get_if<dsl::NormalSummonPermission>(&effect.body);
				if (permission == nullptr)
				{
					continue;
				}

				if (permission->condition.has_value())
				{
					execution::Context context{turn_.turn_player(), card};

					const auto value = interpreter_.evaluate(*permission->condition, context);
					if (!value.has_value())
					{
						// 求不出来 = 条件不成立(判定侧保守)
						continue;
					}

					const auto* satisfied = std::get_if<execution::Boolean>(&*value);
					if (satisfied == nullptr || !static_cast<bool>(*satisfied))
					{
						continue;
					}
				}

				collect(*permission);
			}
		}

		return
				tributes |
				std::views::transform(
					[sources](const std::size_t count) noexcept -> NormalSummonRequirement
					{
						return {.tributes = static_cast<std::uint8_t>(count), .sources = sources};
					}
				) |
				std::ranges::to<std::vector<NormalSummonRequirement>>();
	}

	auto Duel::can_advance_phase() const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		return {};
	}

	auto Duel::can_normal_summon(const state::reference_slot_type card, const domain::FieldColumn column) const noexcept -> result_type<>
	{
		if (auto check = normal_summon_checks(card, column);
			!check)
		{
			return check;
		}

		if (const auto requirements = normal_summon_requirements(card);
			!std::ranges::contains(requirements, 0, &NormalSummonRequirement::tributes))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster requires tributes");
		}

		return {};
	}

	auto Duel::can_tribute_summon(const state::reference_slot_type card, const domain::FieldColumn column, const std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>
	{
		if (auto check = normal_summon_checks(card, column);
			!check)
		{
			return check;
		}

		if (tributes.empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "tribute summon requires tributes");
		}

		// 祭品不能重复
		for (std::size_t i = 0; i < tributes.size(); ++i)
		{
			if (const auto first = tributes.first(i);
				std::ranges::contains(first, tributes[i]))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "duplicate tribute");
			}
		}

		// 每个祭品的来源类别(自己场上/对方场上/手牌/墓地)
		std::vector<domain::SummonMaterialSource> sources{};
		sources.reserve(tributes.size());

		for (const auto tribute: tributes)
		{
			const auto source = tribute_source_of(tribute);

			if (!source.has_value())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "tribute cannot be used as material");
			}

			sources.push_back(*source);
		}

		// 必须存在一种要求能同时容纳这组祭品(数量 + 来源)
		const auto requirements = normal_summon_requirements(card);

		const auto matched = std::ranges::any_of(
			requirements,
			[&](const NormalSummonRequirement& requirement) noexcept -> bool
			{
				if (requirement.tributes != tributes.size())
				{
					return false;
				}

				return std::ranges::all_of(
					sources,
					[&](const domain::SummonMaterialSource source) noexcept -> bool
					{
						return requirement.sources.contains(source);
					}
				);
			}
		);

		if (!matched)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "no summon procedure accepts these tributes");
		}

		return {};
	}

	auto Duel::can_declare_direct_attack(const state::reference_slot_type attacker) const noexcept -> result_type<>
	{
		if (auto check = attack_checks(attacker);
			!check)
		{
			return check;
		}

		const state::Query query{state_};

		// 对方空场:总是可以直击
		if (query.is_zones_empty(domain::opponent_of(turn_.turn_player()), domain::monster_zones))
		{
			return {};
		}

		// 对方有怪兽:只有"可以直接攻击"的效果才能直击
		if (!interpreter_.state_resolver().can_attack_directly(attacker))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "direct attack requires an empty opponent field or a direct-attack effect");
		}

		return {};
	}

	auto Duel::can_declare_attack(const state::reference_slot_type attacker, const state::reference_slot_type target) const noexcept -> result_type<>
	{
		if (auto check = attack_checks(attacker);
			!check)
		{
			return check;
		}

		const state::Query query{state_};

		// 宣言对象必须是对方场上的怪兽(把对象改到自己怪兽身上属于"攻击对象变更")
		if (!std::ranges::contains(query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones), target))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "target must be an opponent monster");
		}

		return {};
	}

	auto Duel::can_change_position(const state::reference_slot_type card, const domain::Position position) const noexcept -> result_type<>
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
			return fail(domain::RejectReason::WRONG_PHASE, "position change requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your monster");
		}

		if (state::zone_of(card) != domain::Zone::MONSTER || !state::is_face_up(card.get()) || !state::is_defense(card.get()) && !state::is_attack(card.get()))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only a face-up monster on the field can change position");
		}

		if (position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::WRONG_POSITION, "position change only supports face-up attack/defense");
		}

		if (state::is_face_up_attack(card.get()) && position == domain::Position::FACE_UP_ATTACK || state::is_face_up_defense(card.get()) && position == domain::Position::FACE_UP_DEFENSE)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "already in that position");
		}

		if (card.get().summoned())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "entered the field this turn");
		}

		if (card.get().position_changed())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "position already changed this turn");
		}

		if (card.get().has_attacked())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster already attacked");
		}

		return {};
	}

	auto Duel::can_flip_summon(const state::reference_slot_type card) const noexcept -> result_type<>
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
			return fail(domain::RejectReason::WRONG_PHASE, "flip summon requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your monster");
		}

		if (state::zone_of(card) != domain::Zone::MONSTER || !state::is_face_down(card.get()))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "flip summon requires a face-down monster on the field");
		}

		// 本回合盖放的不能反转召唤
		if (card.get().summoned())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster was set this turn");
		}

		return {};
	}

	auto Duel::can_activate(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> result_type<>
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

		if (source.get().controller() != actor)
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		const auto zone = state::zone_of(source);
		const auto from_hand = zone == domain::Zone::HAND;

		if (!domain::field_zones.contains(zone) && !from_hand)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect source must be on field or in hand");
		}

		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect cannot be activated");
		}

		const state::Query query{state_};

		// 不能发动效果
		if (query.cannot_activate_effects(source))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "effects cannot be activated");
		}

		// 使用次数:一回合一次 / 卡名一次 / 决斗一次(维度由脚本声明,状态层自己按维度判定)
		if (!query.can_use(source.get(), *definition))
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "effect usage limit reached");
		}

		// 脚本声明的发动区域(空 = 不限制,按卡类型默认)
		if (!activated->activation_zones.empty() && !activated->activation_zones.contains(zone))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "effect cannot be activated in this zone");
		}

		// 手牌发动:只有魔法卡的"卡的发动"
		if (from_hand)
		{
			if (!interpreter_.state_resolver().origin_is_spell_card(source))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "only spells can be activated from hand (set traps first)");
			}

			if (!std::holds_alternative<dsl::CardActivation>(activated->activation))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "hand card requires a card activation");
			}

			if (!spell_activation_placement(source).has_value())
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}

			// 手牌发动(卡的发动)只能在自己回合的主要阶段/战斗阶段
			// - 阶段优先权窗口让"非主阶段"也能发动,但手牌速攻魔法不能借此进入准备/结束阶段
			if (actor != turn_.turn_player() || !(domain::is_main_phase(turn_.phase()) || turn_.phase() == domain::Phase::BATTLE))
			{
				return fail(domain::RejectReason::WRONG_PHASE, "hand activation requires your own main or battle phase");
			}

			// 伤害步骤里不能从手牌发动(盖放的魔陷另由伤害步骤的属性规则决定)
			if (battle_.is_in_damage_step())
			{
				return fail(domain::RejectReason::WRONG_PHASE, "hand activation is not allowed during the damage step");
			}
		}

		// 盖放的魔陷:盖放的当回合不能发动(读移动来源,不额外存状态)
		if (!from_hand && (zone == domain::Zone::SPELL_TRAP || zone == domain::Zone::FIELD_SPELL) && state::is_face_down(source) && query.set_this_turn(source))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "spell/trap set this turn cannot be activated");
		}

		// 里侧表示的怪兽不能发动效果(翻面之后才行;翻转触发的收集发生在翻面之后)
		if (!from_hand && domain::monster_zones.contains(zone) && state::is_face_down(source))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "face-down monster cannot activate its effects");
		}

		// 起动效果只能在自己回合的主要阶段发动
		if (std::holds_alternative<dsl::Ignition>(activated->activation) && (actor != turn_.turn_player() || !domain::is_main_phase(turn_.phase())))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "ignition effect requires your own main phase");
		}

		// 不在窗口里(主动发动)只允许主阶段;窗口内不限阶段
		if (!priority_.has_value() && !domain::is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "activation requires main phase");
		}

		// 发动时点:脚本声明了 activation.source 的效果,只能在对应时点的窗口里发动
		if (const auto* card_activation = std::get_if<dsl::CardActivation>(&activated->activation);
			card_activation != nullptr && card_activation->timing.has_value())
		{
			const auto timed = std::ranges::any_of(
				card_activation->timing->sources,
				[&](const dsl::TriggerSource& s) noexcept -> bool
				{
					const auto index = s.index();
					const auto* event = std::get_if<domain::EventCode>(&s);
					const auto* period_ref = std::get_if<dsl::PeriodRef>(&s);

					LIBASSERT_DEBUG_ASSERT((event != nullptr) != (period_ref != nullptr));

					return std::ranges::any_of(
						current_windows_,
						[&](const dsl::TriggerSource& other) noexcept -> bool
						{
							// 两个触发源是否指同一件事(同一事件码,或同一期间)

							if (other.index() != index)
							{
								return false;
							}

							if (event != nullptr)
							{
								return *event == std::get<domain::EventCode>(other);
							}

							return *period_ref == std::get<dsl::PeriodRef>(other);
						},
						&execution::EventWindow::source
					);
				}
			);

			if (!timed)
			{
				return fail(domain::RejectReason::WRONG_PHASE, "no matching activation timing");
			}
		}

		// 伤害步骤内:按对应步骤只允许特定效果(属性声明;速度另由下面的连锁规则约束)
		if (battle_.is_in_damage_step())
		{
			const auto& properties = definition->properties;
			const auto affects_stats =
					properties.contains(dsl::EffectProperty::ATK_DEF_CHANGE) ||
					properties.contains(dsl::EffectProperty::DAMAGE_CALCULATION);

			const auto damage_step_allowed = [&]() noexcept -> bool
			{
				switch (battle_.damage_step())
				{
					case domain::DamageStep::PERFORM_CALCULATION:
					{
						// 伤害计算时:只有影响攻守的效果可以发动
						return affects_stats;
					}
					case domain::DamageStep::AFTER_CALCULATION:
					case domain::DamageStep::END:
					{
						// 计算后/结束时:攻守已定,只允许明确声明可在伤害步骤发动/无效发动的效果
						return
								properties.contains(dsl::EffectProperty::DAMAGE_STEP) ||
								properties.contains(dsl::EffectProperty::ACTIVATION_NEGATE);
					}
					case domain::DamageStep::START:
					case domain::DamageStep::BEFORE_CALCULATION:
					{
						// 开始/计算前:可以影响攻守,也可以声明可在伤害步骤发动的效果
						return
								affects_stats ||
								properties.contains(dsl::EffectProperty::DAMAGE_STEP) ||
								properties.contains(dsl::EffectProperty::ACTIVATION_NEGATE);
					}
					default: // NOLINT(clang-diagnostic-covered-switch-default)
					{
						std::unreachable();
					}
				}
			}();

			if (!damage_step_allowed)
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "effect cannot be activated in this damage step");
			}
		}

		// 响应窗口的第一环也必须是快速效果(2速+)
		if (priority_.has_value() && chain_.empty() && !domain::is_fast_effect(effect_speed(source, effect)))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "response window requires a fast effect");
		}

		// 咒文速度:连锁中必须不低于最后一环,且至少 2 速(1速不能连锁)
		if (!chain_.empty())
		{
			const auto speed = std::to_underlying(effect_speed(source, effect));
			const auto last = std::to_underlying(chain_.back().speed());

			if (speed < last || speed < std::to_underlying(domain::EffectSpeed::QUICK))
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "spell speed too low to chain");
			}
		}

		const execution::Context context{source.get().controller(), source};
		const auto check = interpreter_.can_activate(*activated, context);

		// 判不出来(求值失败/缺实现)不等于"可用":拒绝,不把半截状态留给执行段
		if (check.verdict == execution::Feasibility::UNKNOWN)
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation check could not be evaluated");
		}

		if (check.rejected())
		{
			return fail(check.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation check failed");
		}

		return {};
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

		const auto& resolver = interpreter_.state_resolver();

		const auto is_spell = resolver.origin_is_spell_card(card);
		const auto is_trap = resolver.origin_is_trap_card(card);

		if (!is_spell && !is_trap)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only spells/traps can be set");
		}

		const state::Query query{state_};

		const auto* field_spell = std::get_if<domain::FieldSpellPlacement>(&placement);
		const auto* spell_trap = std::get_if<domain::SpellTrapPlacement>(&placement);

		if (field_spell != nullptr)
		{
			// 场地魔法只能盖在场地魔法区
			if (!resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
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
			if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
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

	auto Duel::advance_phase() noexcept -> result_type<>
	{
		if (auto check = can_advance_phase();
			!check)
		{
			return check;
		}

		if (turn_.advance_phase())
		{
			// 结束阶段入场:先做手牌调整,再开阶段时点
			if (turn_.phase() == domain::Phase::END)
			{
				if (auto adjusted = enforce_hand_limit();
					!adjusted)
				{
					return adjusted;
				}
			}

			return open_current_phase_window();
		}

		// 已是END:结束回合并开启下一回合
		if (!turn_.end_turn())
		{
			return fail(domain::RejectReason::WRONG_PHASE, "cannot end turn");
		}

		return begin_turn();
	}

	auto Duel::normal_summon(const state::reference_slot_type card, const domain::FieldColumn column, const bool setting) noexcept -> result_type<>
	{
		if (auto check = can_normal_summon(card, column);
			!check)
		{
			return check;
		}

		// 判定已覆盖所有拒绝条件,以下不再失败
		const auto from = card.get().placement();
		const auto subtypes = interpreter_.state_resolver().card_subtypes(card);

		state::Modify modify{state_};

		const domain::MonsterPlacement placement{.column = column, .position = setting ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK};
		modify.place(modify.acquire(card), turn_.turn_player(), placement);
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			turn_.turn_player(),
			domain::SummonMethod::NORMAL,
			from,
			{}
		);

		turn_state_.normal_summoned = true;

		// 宣言 → 之际(可被无效) → 成功;里侧守备出场按盖放处理,但同样可被无效

		const execution::EventWindow declared{domain::EventCode::NORMAL_SUMMON_DECLARED, card};
		if (auto opened = open_timing({&declared, 1});
			!opened)
		{
			return opened;
		}

		// 之际窗口:对方可以先发动"无效召唤"类快速效果(神之宣告)
		if (auto opened = run_priority_window(domain::opponent_of(turn_.turn_player()), {&declared, 1});
			!opened)
		{
			return opened;
		}

		if (card.get().summon_negated())
		{
			return finish_negated_summon(card, domain::EventCode::NORMAL_SUMMON_NEGATED);
		}

		// 表侧出场 = 召唤成功;里侧守备出场 = 盖放,不触发"召唤成功时"
		const auto event = setting ? domain::EventCode::MONSTER_SET : domain::EventCode::NORMAL_SUMMON_SUCCESS;
		execution::EventWindow window{event, card};

		if (auto opened = open_timing({&window, 1});
			!opened)
		{
			return opened;
		}

		// 召唤成功的响应窗口:回合玩家先,放过后对方可以发动快速效果
		return run_priority_window(turn_.turn_player(), {&window, 1});
	}

	auto Duel::tribute_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const bool setting,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> result_type<>
	{
		if (auto check = can_tribute_summon(card, column, tributes);
			!check)
		{
			return check;
		}

		const auto from = card.get().placement();
		const auto subtypes = interpreter_.state_resolver().card_subtypes(card);

		state::Modify modify{state_};

		std::vector<execution::EventWindow> windows{};

		// 先解放祭品;解放与召唤成功进同一时点
		for (const auto tribute: tributes)
		{
			modify.move_to_graveyard(modify.acquire(tribute), {domain::Reason::RELEASE});

			windows.emplace_back(domain::EventCode::RELEASED, tribute);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, tribute);
		}

		const domain::MonsterPlacement placement{.column = column, .position = setting ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK};
		modify.place(modify.acquire(card), turn_.turn_player(), placement);
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			turn_.turn_player(),
			domain::SummonMethod::TRIBUTE,
			from,
			state::reference_slots_type{tributes.begin(), tributes.end()}
		);

		turn_state_.normal_summoned = true;

		// 宣言 → 之际(可被无效) → 成功

		windows.emplace_back(domain::EventCode::NORMAL_SUMMON_DECLARED, card);
		if (auto opened = open_timing(windows);
			!opened)
		{
			return opened;
		}

		const execution::EventWindow declared{domain::EventCode::NORMAL_SUMMON_DECLARED, card};

		// 之际窗口:对方可以先发动"无效召唤"类快速效果
		if (auto opened = run_priority_window(domain::opponent_of(turn_.turn_player()), {&declared, 1});
			!opened)
		{
			return opened;
		}

		if (card.get().summon_negated())
		{
			return finish_negated_summon(card, domain::EventCode::NORMAL_SUMMON_NEGATED);
		}

		// 表侧出场 = 召唤成功;里侧守备出场 = 盖放,不触发"召唤成功时"
		const auto event = setting ? domain::EventCode::MONSTER_SET : domain::EventCode::NORMAL_SUMMON_SUCCESS;
		windows.emplace_back(event, card);

		return open_timing(windows);
	}

	auto Duel::change_position(const state::reference_slot_type card, const domain::Position position) noexcept -> result_type<>
	{
		if (auto check = can_change_position(card, position);
			!check)
		{
			return check;
		}

		state::Modify modify{state_};

		const auto flipped = modify.change_position(modify.acquire(card), position);

		execution::EventWindowList windows{};
		windows.emplace_back(domain::EventCode::POSITION_CHANGED, card);

		if (flipped)
		{
			windows.emplace_back(domain::EventCode::FLIP, card);
		}

		return open_timing(windows);
	}

	auto Duel::flip_summon(const state::reference_slot_type card) noexcept -> result_type<>
	{
		if (auto check = can_flip_summon(card);
			!check)
		{
			return check;
		}

		state::Modify modify{state_};

		const auto from = card.get().placement();
		const auto subtypes = interpreter_.state_resolver().card_subtypes(card);

		modify.flip_summon(modify.acquire(card));

		// 反转召唤是一次召唤
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			turn_.turn_player(),
			domain::SummonMethod::FLIP,
			from,
			{}
		);

		// 宣言 → 之际(可被无效) → 成功

		// - 反转召唤在被无效时怪兽送墓(RULE),不开翻转/成功时点
		const execution::EventWindow declared{domain::EventCode::FLIP_SUMMON_DECLARED, card};
		if (auto opened = open_timing({&declared, 1});
			!opened)
		{
			return opened;
		}

		if (auto opened = run_priority_window(domain::opponent_of(turn_.turn_player()), {&declared, 1});
			!opened)
		{
			return opened;
		}

		if (card.get().summon_negated())
		{
			return finish_negated_summon(card, domain::EventCode::FLIP_SUMMON_NEGATED);
		}

		execution::EventWindowList windows{};
		windows.emplace_back(domain::EventCode::FLIP, card);
		windows.emplace_back(domain::EventCode::FLIP_SUMMON_SUCCESS, card);

		if (auto opened = open_timing(windows);
			!opened)
		{
			return opened;
		}

		// 反转召唤成功的响应窗口:回合玩家先,放过后对方可以发动快速效果
		const execution::EventWindow window{domain::EventCode::FLIP_SUMMON_SUCCESS, card};
		return run_priority_window(turn_.turn_player(), {&window, 1});
	}

	auto Duel::declare_direct_attack(const state::reference_slot_type attacker) noexcept -> result_type<>
	{
		if (auto check = can_declare_direct_attack(attacker);
			!check)
		{
			return check;
		}

		return resolve_attack(attacker, std::nullopt);
	}

	auto Duel::declare_attack(const state::reference_slot_type attacker, const state::reference_slot_type target) noexcept -> result_type<>
	{
		if (auto check = can_declare_attack(attacker, target);
			!check)
		{
			return check;
		}

		return resolve_attack(attacker, target);
	}

	auto Duel::activate(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		if (auto check = can_activate(source, effect);
			!check)
		{
			return check;
		}

		// 第一环
		chain_.clear();

		if (auto opened = append_chain_link(source, effect);
			!opened)
		{
			return opened;
		}

		// 连锁窗口 → 结算
		const auto opened = run_chain_window();

		priority_.reset();

		if (!opened)
		{
			chain_.clear();

			return opened;
		}

		execution::EventWindowList windows{};
		const auto settled = settle_chain(windows);

		chain_.clear();

		if (!settled)
		{
			return settled;
		}

		return open_timing(windows);
	}

	auto Duel::set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) noexcept -> result_type<>
	{
		if (auto check = can_set_spell_trap(card, placement);
			!check)
		{
			return check;
		}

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
		return open_timing({&window, 1});
	}

	auto Duel::catalog() const noexcept -> std::vector<CatalogAction>
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		std::vector<CatalogAction> actions{};

		// 连锁窗口里只能"发动"或放过
		if (priority_.has_value())
		{
			return {CatalogAction::ACTIVATE};
		}

		// 总是可以推进阶段
		actions.push_back(CatalogAction::ADVANCE_PHASE);

		if (domain::is_main_phase(turn_.phase()))
		{
			// 主要阶段:出场(通常召唤/反转召唤) → 场上形态 → 发动/盖放
			actions.push_back(CatalogAction::NORMAL_SUMMON);
			actions.push_back(CatalogAction::SET_SUMMON);
			actions.push_back(CatalogAction::FLIP_SUMMON);
			actions.push_back(CatalogAction::CHANGE_POSITION);
			actions.push_back(CatalogAction::ACTIVATE);
			actions.push_back(CatalogAction::SET_SPELL_TRAP);
		}

		if (turn_.phase() == domain::Phase::BATTLE)
		{
			// 战斗阶段可以攻击宣言
			actions.push_back(CatalogAction::DECLARE_ATTACK);
		}

		return actions;
	}

	auto Duel::expand(const CatalogAction action) const noexcept -> std::vector<CatalogEntry>
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		switch (action)
		{
			case CatalogAction::ADVANCE_PHASE:
			{
				return expand_advance_phase();
			}
			case CatalogAction::NORMAL_SUMMON:
			{
				return expand_normal_summon();
			}
			case CatalogAction::SET_SUMMON:
			{
				return expand_set_summon();
			}
			case CatalogAction::DECLARE_ATTACK:
			{
				return expand_declare_attack();
			}
			case CatalogAction::ACTIVATE:
			{
				return expand_activate();
			}
			case CatalogAction::CHANGE_POSITION:
			{
				return expand_change_position();
			}
			case CatalogAction::FLIP_SUMMON:
			{
				return expand_flip_summon();
			}
			case CatalogAction::SET_SPELL_TRAP:
			{
				return expand_set_spell_trap();
			}
		}

		return {};
	}

	auto Duel::snapshot() const noexcept -> Snapshot
	{
		// 连锁/优先权/进行中攻击/当前窗口都不进入快照:只允许在"动作处理完"的安全同步点取快照
		LIBASSERT_DEBUG_ASSERT(chain_.empty() && "snapshot requires an idle chain");
		LIBASSERT_DEBUG_ASSERT(!priority_.has_value() && "snapshot requires no priority window");
		LIBASSERT_DEBUG_ASSERT(!pending_attack_.has_value() && "snapshot requires no pending attack");
		LIBASSERT_DEBUG_ASSERT(current_windows_.empty() && "snapshot requires no active event window");

		const state::Query query{state_};

		const auto to_handle = [this](const state::reference_slot_type card) noexcept -> Handle
		{
			return handles_.handle_of(card).value_or(Handle{});
		};

		return
		{
				.random_sequence = [&] noexcept -> std::string
				{
					// 随机源:按文本序列化,恢复时同格式读回
					std::ostringstream stream{};
					stream << random_;

					return std::move(stream).str();
				}(),
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.battle_step = battle_.battle_step(),
				.damage_step = battle_.is_in_damage_step() ? battle_.damage_step() : domain::DamageStep::START,
				.normal_summoned = turn_state_.normal_summoned,
				.outcome = outcome_,
				.state =
				{
						.cards = [&] noexcept -> std::map<Handle, Snapshot::CardState>
						{
							std::map<Handle, Snapshot::CardState> result{};

							// 所有卡牌实例
							for (const auto card: query.instances())
							{
								const auto& instance = card.get();
								const auto& card_state = instance.state();

								Snapshot::CardState record
								{
										.code = card_state.code,
										.owner = card_state.owner,
										.controller = card_state.controller,
										.placement = card_state.placement,
										.overlays = instance.overlays() | std::views::transform(to_handle) | std::ranges::to<Snapshot::reference_slots_type>(),
										.face_up_generation = card_state.face_up_generation,
										.permanent_flags = card_state.permanent_flags,
										.turn_flags = card_state.turn_flags,
										.move_provenance =
										{
												.controller = card_state.move_provenance.controller,
												.reason = card_state.move_provenance.reason,
												.turn_id = card_state.move_provenance.turn_id,
												.placement = card_state.move_provenance.placement,
												.effect = card_state.move_provenance.effect,
										},
										.summon_record =
										{
												.controller = card_state.summon_record.controller,
												.method = card_state.summon_record.method,
												.turn_id = card_state.summon_record.turn_id,
												.from = card_state.summon_record.from,
												.materials = card_state.summon_record.materials | std::views::transform(to_handle) | std::ranges::to<Snapshot::reference_slots_type>(),
										},
										.script_states = [&]() noexcept -> std::vector<Snapshot::CardState::ScriptStatePerCard>
										{
											std::vector<Snapshot::CardState::ScriptStatePerCard> script_states{};
											script_states.reserve(card_state.script_states.size());

											for (const auto& [key, lifetime, payload]: card_state.script_states)
											{
												std::visit(
													utility::Overloaded
													{
															[&](const state::ScriptStatePerCard::value_type& value) noexcept -> void
															{
																script_states.emplace_back(key, lifetime, value);
															},
															[&](const state::reference_slot_type& target) noexcept -> void
															{
																script_states.emplace_back(key, lifetime, to_handle(target));
															},
															[]([[maybe_unused]] const auto& unhandled) noexcept-> void
															{
																std::unreachable();
															}
													},
													payload
												);
											}

											return script_states;
										}(),
										.effect_uses = card_state.effect_uses,
								};

								result.emplace(to_handle(card), std::move(record));
							}

							return result;
						}(),
						.player_boards = [&] noexcept -> std::array<Snapshot::State::PlayerBoard, 2>
						{
							std::array<Snapshot::State::PlayerBoard, 2> player_boards{};

							// 双方面板:生命值 + 卡组顺序
							for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
							{
								auto& board = player_boards[std::to_underlying(player)];
								board.life_points = query.life_points(player);

								for (const auto card: query.collect_zone_card(player, domain::Zone::DECK))
								{
									board.deck_zones.push_back(to_handle(card));
								}
							}

							return player_boards;
						}(),
						.hidden_data = query.hidden_data(),
						.player_states = query.player_states(),
						.lingering_modifiers = [&]() noexcept -> Snapshot::State::LingeringModifierList
						{
							return
									query.lingering_modifiers() |
									std::views::transform(
										[&](const state::LingeringModifier& modifier) noexcept -> Snapshot::State::LingeringModifier
										{
											return
											{
													.source = to_handle(modifier.source),
													.target = to_handle(modifier.target),
													.primitive = modifier.primitive,
													.lifetime = modifier.lifetime,
													.args = modifier.args
											};
										}
									) |
									std::ranges::to<Snapshot::State::LingeringModifierList>();
						}(),
				},
		};
	}

	auto Duel::restore(const Snapshot& snapshot) noexcept -> result_type<>
	{
		// 先做快照自检:失败必须发生在改动状态之前
		for (const auto& deck_zones: snapshot.state.player_boards | std::views::transform(&Snapshot::State::PlayerBoard::deck_zones))
		{
			for (const auto handle: deck_zones)
			{
				if (!snapshot.state.cards.contains(handle))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot deck references unknown handle");
				}
			}
		}

		initialized_ = false;

		state::Modify modify{state_};

		// ========================
		// Snapshot::random_sequence ==> random
		// ========================

		{
			std::istringstream stream{snapshot.random_sequence};
			stream >> random_;
		}

		// ========================
		// Snapshot::turn_id + Snapshot::turn_player + Snapshot::phase ==> Turn
		// ========================

		turn_ = {snapshot.turn_player, snapshot.turn_id, snapshot.phase};

		// ========================
		// Snapshot::battle_step + Snapshot::damage_step ==> Battle
		// ========================

		battle_ = {snapshot.battle_step, snapshot.damage_step};

		// ========================
		// Snapshot::normal_summoned ==> TurnState
		// ========================

		turn_state_ = {};
		turn_state_.normal_summoned = snapshot.normal_summoned;

		// ========================
		// Snapshot::outcome ==> Outcome
		// ========================

		outcome_ = snapshot.outcome;

		// ========================
		// Snapshot::state.cards ==> State + HandleTable
		// ========================

		state_.reset();
		handles_.clear();
		// 建实例并恢复handle
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			auto& instance = state_.create_card(record.owner, record.code);
			handles_.rebind(handle, instance);
		}
		// 把卡放回各自位置(容器成员关系)
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			const auto resolved = handles_.resolve(handle);
			if (!resolved.has_value())
			{
				// FIXME: 理论上不会出现这种情况,但是如果真的出现了,如何恢复现场?
				return fail(domain::RejectReason::INVALID_TARGET, "snapshot handle unresolved");
			}

			if (const auto* displaced = modify.place(modify.acquire(*resolved), record.controller, record.placement);
				displaced != nullptr)
			{
				// 两份记录抢同一个槽位:快照自相矛盾
				// FIXME: 理论上不会出现这种情况,但是如果真的出现了,如何恢复现场?
				return fail(domain::RejectReason::INVALID_TARGET, "snapshot places two cards in one slot");
			}
		}
		// ========================
		// Snapshot::state.player_boards ==> State
		// 必须在`写回每张卡的运行时状态`之前,否则其正确的移动状态会因`modify.move_to_deck_top`被覆盖
		// ========================

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			const auto& player_board = snapshot.state.player_boards[std::to_underlying(player)];

			// 生命值
			modify.set_life_points(player, player_board.life_points);

			// 卡组顺序
			for (const auto handle: player_board.deck_zones)
			{
				const auto resolved = handles_.resolve(handle);
				if (!resolved.has_value())
				{
					// FIXME: 理论上不会出现这种情况,但是如果真的出现了,如何恢复现场?
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot handle unresolved");
				}

				modify.move_to_deck_top(modify.acquire(*resolved), {domain::Reason::RULE});
			}
		}

		// ========================
		// Snapshot::state.cards ==> State + HandleTable
		// ========================

		// 写回每张卡的运行时状态
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			const auto resolved = handles_.resolve(handle);
			if (!resolved.has_value())
			{
				// FIXME: 理论上不会出现这种情况,但是如果真的出现了,如何恢复现场?
				return fail(domain::RejectReason::INVALID_TARGET, "snapshot handle unresolved");
			}

			state::CardState card_state
			{
					.code = record.code,
					.owner = record.owner,
					.controller = record.controller,
					.placement = record.placement,
					.overlays = {},
					.face_up_generation = record.face_up_generation,
					.permanent_flags = record.permanent_flags,
					.turn_flags = record.turn_flags,
					.move_provenance =
					{
							.controller = record.move_provenance.controller,
							.reason = record.move_provenance.reason,
							.turn_id = record.move_provenance.turn_id,
							.placement = record.move_provenance.placement,
							.effect = record.move_provenance.effect,
					},
					.summon_record =
					{
							.controller = record.summon_record.controller,
							.method = record.summon_record.method,
							.turn_id = record.summon_record.turn_id,
							.from = record.summon_record.from,
							.materials = {},
					},
					.script_states = [&]() noexcept -> state::ScriptStatePerCardList
					{
						state::ScriptStatePerCardList result{};
						result.reserve(record.script_states.size());

						for (const auto& [key, lifetime, payload]: record.script_states)
						{
							std::visit(
								utility::Overloaded
								{
										[&](const Snapshot::CardState::ScriptStatePerCard::value_type& value) noexcept -> void
										{
											result.emplace_back(key, lifetime, value);
										},
										[&](const Handle& target) noexcept -> void
										{
											const auto reference = handles_.resolve(target);
											LIBASSERT_DEBUG_ASSERT(reference.has_value());

											result.emplace_back(key, lifetime, *reference);
										},
										[]([[maybe_unused]] const auto& unhandled) noexcept -> void
										{
											std::unreachable();
										}
								},
								payload
							);
						}

						return result;
					}(),
					.effect_uses = [&record] noexcept -> state::EffectUseList
					{
						state::EffectUseList result{};
						result.reserve(record.effect_uses.size());

						for (const auto& [effect, kind, count, user, generation]: record.effect_uses)
						{
							result.emplace_back(effect, kind, count, user, generation);
						}

						return result;
					}(),
			};

			for (const auto overlay: record.overlays)
			{
				const auto reference = handles_.resolve(overlay);
				if (!reference.has_value())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot overlay unresolved");
				}

				card_state.overlays.push_back(*reference);
			}

			for (const auto material: record.summon_record.materials)
			{
				const auto reference = handles_.resolve(material);
				if (!reference.has_value())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot summon material unresolved");
				}

				card_state.summon_record.materials.push_back(*reference);
			}

			modify.restore(modify.acquire(*resolved), std::move(card_state));
		}

		// ========================
		// Snapshot::state.hidden_data + Snapshot::state.player_states + Snapshot::state.lingering_modifiers  ==> State
		// ========================

		{
			auto lingering_modifiers =
					snapshot.state.lingering_modifiers |
					std::views::transform(
						[&](const Snapshot::State::LingeringModifier& modifier) noexcept -> state::LingeringModifier
						{
							const auto source = handles_.resolve(modifier.source);
							const auto target = handles_.resolve(modifier.target);
							LIBASSERT_DEBUG_ASSERT(source.has_value() && target.has_value());

							return
							{
									.source = *source,
									.target = *target,
									.primitive = modifier.primitive,
									.lifetime = modifier.lifetime,
									.args = modifier.args
							};
						}
					) |
					std::ranges::to<state::LingeringModifierList>();

			modify.restore(snapshot.turn_id, snapshot.state.hidden_data, snapshot.state.player_states, std::move(lingering_modifiers));
		}

		// ========================
		// 收尾
		// ========================

		// 连锁/优先权/进行中攻击/当前窗口都不进入快照:恢复后一律清空
		chain_.clear();
		priority_.reset();
		pending_attack_.reset();
		current_windows_.clear();

		initialized_ = true;

		return {};
	}
}
