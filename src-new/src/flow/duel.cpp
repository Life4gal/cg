#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <set>
#include <sstream>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>
#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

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

		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}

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

		// 未声明发动区域的起动效果默认只在场上发动,墓地必须显式声明
		[[nodiscard]] auto is_graveyard_ignition(const dsl::ActivatedEffect& effect) noexcept -> bool
		{
			return std::holds_alternative<dsl::Ignition>(effect.activation) && effect.activation_zones.contains(domain::Zone::GRAVEYARD);
		}
	}

	auto Duel::AttackWindow::interrupted(const domain::Player player, const execution::PendingEventList& events) const noexcept -> bool
	{
		const auto card = attacker.card();
		if (
			!attacker.related() ||
			!state::is_monster_zone(card) ||
			card.get().controller() != player ||
			!state::is_face_up_attack(card) ||
			card.get().cannot_attack()
		)
		{
			return true;
		}

		// 当前可宣言攻击的怪兽均为表侧攻击表示
		// 若本环内先转守备再转回,仅检查最终表示形式会漏判
		return std::ranges::any_of(
			events,
			[card](const execution::PendingEvent& event) noexcept -> bool
			{
				return event.code == domain::EventCode::POSITION_CHANGED && std::ranges::contains(event.payload.cards, card);
			}
		);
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

	auto Duel::begin_turn() noexcept -> execution::Task<result_type<>>
	{
		state::Modify modify{state_};

		const auto turn_id = turn_.turn_id();

		modify.set_turn_id(turn_id);
		turn_state_ = TurnState{};

		// 回合内标记(不可攻击/已攻击/形态变更/反转召唤/本回合出场)在回合边界清空
		modify.clear_turn_flags();

		co_return co_await enter_draw_phase();
	}

	auto Duel::open_current_phase_window() noexcept -> execution::Task<result_type<>>
	{
		const execution::EventWindow window{dsl::PeriodRef{turn_.phase()}};

		if (turn_.phase() == domain::Phase::END)
		{
			// 阶段入口的必发只收集一次
			// 选发由持有优先权的玩家逐次决定,可以和快速效果一起选择
			if (auto opened = co_await open_timing({&window, 1});
				!opened || outcome_.has_value())
			{
				co_return opened;
			}

			auto holder = turn_.turn_player();
			for (std::size_t round = 0; round < max_timing_rounds; round += 1)
			{
				execution::Chain chain{};
				utility::ScopedValue saved{current_windows_, {window}};

				auto resolved = co_await resolve_chain(chain, Priority{holder});
				if (!resolved || outcome_.has_value() || chain.empty())
				{
					co_return resolved;
				}

				// 链后事件和快速效果机会都结束后,由刚才开链的玩家继续决定阶段动作
				holder = chain.front().controller();
			}
			co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "end phase rounds exceeded");
		}

		// 主要阶段由回合玩家直接选择动作,时点有诱发入链才进入响应
		if (domain::is_main_phase(turn_.phase()))
		{
			co_return co_await open_timing({&window, 1});
		}

		co_return co_await open_timing({&window, 1}, FreeChain::TURN_PLAYER);
	}

	auto Duel::enter_draw_phase() noexcept -> execution::Task<result_type<>>
	{
		// 先手第一回合不通常抽卡,仍有抽卡阶段的响应窗口
		if (turn_.is_first_turn())
		{
			co_return co_await open_current_phase_window();
		}

		const state::Query query{state_};
		state::Modify modify{state_};

		const auto turn_player = turn_.turn_player();
		const auto peek_result = query.deck_peek(turn_player, 1);
		if (peek_result.insufficient())
		{
			settle_losses({turn_player}, domain::WinReason::DECK_OUT);

			co_return {};
		}

		auto cards = modify.draw_cards(peek_result);
		const auto amount = static_cast<execution::EventPayload::value_type>(cards.size());

		std::vector<execution::EventWindow> windows{};
		windows.emplace_back(dsl::PeriodRef{domain::Phase::DRAW});
		windows.emplace_back(domain::EventCode::CARD_DRAWN, std::move(cards), turn_player, amount).same_batch = true;

		co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
	}

	auto Duel::enforce_hand_limit() noexcept -> execution::Task<result_type<>>
	{
		const auto player = turn_.turn_player();

		const state::Query query{state_};
		// 调整弃牌可能引发检索等效果,处理完按新的手牌数重新检查
		for (std::size_t round = 0; ; ++round)
		{
			const auto hand = query.collect_zone_card(player, domain::Zone::HAND);

			if (hand.size() <= max_hand_count)
			{
				co_return {};
			}

			if (round == max_timing_rounds)
			{
				co_return fail(domain::RejectReason::CANNOT_ACTIVATE, "hand adjustment rounds exceeded");
			}

			const auto excess = hand.size() - max_hand_count;
			const auto chosen = co_await decisions_.ask<execution::CardSelectionDecision>(
				{
						.player = player,
						.kind = execution::CardSelectionKind::ORDINARY,
						.min = excess,
						.max = excess,
						.candidates = hand
				}
			);

			// 选择结果必须是手牌里的不重复实例;不合格直接拒绝,不替玩家猜
			const auto valid =
					chosen.size() == excess && std::ranges::all_of(
						chosen,
						[&](const state::reference_slot_type card) noexcept -> bool
						{
							return std::ranges::contains(hand, card) && std::ranges::count(chosen, card) == 1;
						}
					);

			if (!valid)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "hand limit discard selection rejected");
			}

			state::Modify modify{state_};

			execution::EventWindowList windows{};
			for (const auto card: chosen)
			{
				modify.move_to_graveyard(modify.acquire(card), {domain::Reason::DISCARD, domain::Reason::RULE});

				windows.emplace_back(domain::EventCode::DISCARDED, card);
				windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
			}

			windows.group_from(0);
			if (auto adjusted = co_await open_timing(windows, FreeChain::NONE);
				!adjusted || outcome_.has_value())
			{
				co_return adjusted;
			}
		}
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

		const auto& resolver = executor_.state_resolver();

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

	auto Duel::place_normal_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const bool setting,
		const domain::SummonMethod method,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> execution::Task<result_type<>>
	{
		const auto check = method == domain::SummonMethod::TRIBUTE ? can_tribute_summon(card, column, tributes) : can_normal_summon(card, column);
		if (!check)
		{
			co_return check;
		}

		turn_state_.normal_summoned = true;

		state::Modify modify{state_};
		execution::EventWindowList windows{};
		// 祭品已经解放,相关诱发等盖放完成或召唤结果确定后一起处理
		for (const auto tribute: tributes)
		{
			modify.move_to_graveyard(modify.acquire(tribute), {domain::Reason::RELEASE});
			windows.emplace_back(domain::EventCode::RELEASED, tribute);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, tribute);
		}
		windows.group_from(0);

		const auto from = card.get().placement();
		const domain::MonsterPlacement placement{.column = column, .position = setting ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK};
		modify.place(modify.acquire(card), placement);

		if (setting)
		{
			// 盖放与召唤共用次数,但没有召唤宣言和召唤成功时点
			windows.break_effect();
			windows.emplace_back(domain::EventCode::MONSTER_SET, card);
			co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
		}

		co_return co_await finish_summon(card, method, from, std::move(windows), tributes);
	}

	auto Duel::resolve_summon(
		const state::reference_slot_type card,
		const domain::SummonMethod method,
		const domain::Placement& from,
		execution::EventWindowList& windows,
		result_type<>& decision,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> execution::Task<result_type<>>
	{
		// 解放或原链处理仍能引发诱发,召唤宣言已越过它们的即时响应时点
		windows.break_effect();

		const auto flip = method == domain::SummonMethod::FLIP;
		const auto declared = flip ? domain::EventCode::FLIP_SUMMON_DECLARED : domain::EventCode::NORMAL_SUMMON_DECLARED;
		const state::CardRelation relation{card};

		// 召唤之际只建立一条响应链
		// 先确定召唤结果,再统一处理连锁产生的事件
		execution::Chain chain{};
		const auto before = windows.size();
		domain::EventCode negated;
		{
			utility::ScopedValue saved{current_windows_, execution::EventWindowList{}};
			const auto& declaration = current_windows_.emplace_back(declared, card);
			negated = *summon_negated_event(declaration);

			if (auto opened = co_await run_chain_window(chain, Priority{turn_.turn_player()});
				!opened && decision)
			{
				decision = std::move(opened);
			}
		}

		if (!chain.empty())
		{
			if (auto settled = co_await settle_chain(chain, windows, decision);
				!settled || outcome_.has_value())
			{
				co_return settled;
			}
		}

		const auto still_present = relation.related() && state::is_monster_zone(card);
		const auto failed =
				!chain.empty() && std::ranges::any_of(
					std::span{windows}.subspan(before),
					[negated, card](const execution::EventWindow& window) noexcept -> bool
					{
						return window.source == dsl::TriggerSource{negated} && window.payload.sole_card() == &card.get();
					}
				);

		state::Modify modify{state_};
		if (still_present && failed)
		{
			// 只无效而未移走时才按规则送墓,保留效果破坏的原因和事件
			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}
		else if (still_present)
		{
			// 宣言后的响应链可能又产生了事件
			// 召唤成功时,这些事件也已越过即时响应时点
			windows.break_effect();

			// 召唤成立后才记录召唤方式与素材,无效时保留此前的正规召唤经历
			modify.set_summon_record(
				modify.acquire(card),
				executor_.state_resolver().card_subtypes(card),
				card.get().controller(),
				method,
				from,
				state::reference_slots_type{tributes.begin(), tributes.end()}
			);
			if (flip)
			{
				windows.emplace_back(domain::EventCode::FLIP, card);
			}
			windows.emplace_back(flip ? domain::EventCode::FLIP_SUMMON_SUCCESS : domain::EventCode::NORMAL_SUMMON_SUCCESS, card).same_batch = flip;
		}

		co_return {};
	}

	auto Duel::finish_summon(
		const state::reference_slot_type card,
		const domain::SummonMethod method,
		const domain::Placement& from,
		execution::EventWindowList windows,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> execution::Task<result_type<>>
	{
		result_type<> decision{};
		if (auto summoned = co_await resolve_summon(card, method, from, windows, decision, tributes);
			!summoned)
		{
			co_return summoned;
		}
		const auto result = co_await open_timing(windows, FreeChain::TURN_PLAYER);
		co_return decision ? result : decision;
	}

	auto Duel::spell_activation_placement(const state::reference_slot_type card) const noexcept -> std::optional<domain::Placement>
	{
		const state::Query query{state_};

		const auto& resolver = executor_.state_resolver();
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
		const auto& resolver = executor_.state_resolver();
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

	auto Duel::can_start_end_phase_effect() const noexcept -> bool
	{
		// 同在结束阶段的链后快速窗口、手牌调整都不能发动阶段选发效果
		return chain_window_.has_value() && chain_window_->chain.get().empty() && is_end_phase_window(current_windows_);
	}

	auto Duel::chain_candidates(const domain::Player player) const noexcept -> std::vector<execution::ChainResponseChoice>
	{
		const state::Query query{state_};

		const auto& resolver = executor_.state_resolver();

		std::vector<execution::ChainResponseChoice> choices{};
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

				execution::Context context{player, card};
				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				if (const auto speed = check_activation(context, ref))
				{
					choices.push_back({.source = card, .effect = ref, .speed = *speed});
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

		return choices;
	}

	auto Duel::append_chain_link(execution::Chain& chain, const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> execution::Task<result_type<>>
	{
		// 玩家只选效果
		// 翻面或落场前按同一套规则重新判定,将事件留在实际入链的上下文中
		execution::Context context{source.get().controller(), source};
		const auto speed = check_activation(context, effect);
		if (!speed)
		{
			co_return std::unexpected{speed.error()};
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
				co_return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}

			state::Modify modify{state_};
			modify.place(modify.acquire(source), *placement);
		}

		execution::ChainLink link{context.controller, *speed, source, effect, std::move(context)};
		if (const auto result = co_await executor_.commit_link_task(chain, link);
			!result.feasible())
		{
			co_return fail(result.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation failed");
		}

		co_return {};
	}

	auto Duel::run_chain_window(execution::Chain& chain, const Priority initial) noexcept -> execution::Task<result_type<>>
	{
		LIBASSERT_DEBUG_ASSERT(!chain_window_.has_value());
		utility::ScopedValue window{chain_window_, std::optional{ChainWindow{.chain = chain, .priority = initial}}};

		auto& priority = chain_window_->priority;

		result_type<> result{};
		while (!priority.both_passed() && chain.size() < execution::ChainResponseDecision::max_length)
		{
			const auto player = priority.holder_player();

			const auto candidates = chain_candidates(player);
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
			result = co_await append_chain_link(chain, choice.source, choice.effect);
			if (!result)
			{
				break;
			}

			// 发动者即当前持有者;优先权交给对方,对方成为新的发起者
			priority.transfer();
		}

		co_return result;
	}

	auto Duel::resolve_chain(execution::Chain& chain, const Priority initial) noexcept -> execution::Task<result_type<>>
	{
		// 连锁窗口 → 结算
		// 拒绝响应不会撤销已成立的发动
		// 先结算已有链环,再报告本次响应错误
		auto response = co_await run_chain_window(chain, initial);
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
		const state::Query query{state_};
		state::Modify modify{state_};

		resolving.build();

		// 只暂存连锁 1 已选定、需要等本条连锁结束才进行召唤的怪兽
		state::reference_slots_type after_chain{};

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
		for (const auto card: after_chain)
		{
			const auto zones = query.collect_monster_empty_zone(card.get().controller());
			if (state::zone_of(card) != domain::Zone::HAND || zones.empty())
			{
				continue;
			}

			const auto from = card.get().placement();
			modify.place(modify.acquire(card), domain::MonsterPlacement{.column = zones.front().column, .position = domain::Position::FACE_UP_ATTACK});

			if (auto summoned = co_await resolve_summon(card, domain::SummonMethod::NORMAL, from, windows, decision, {});
				!summoned || outcome_.has_value())
			{
				co_return summoned;
			}
		}
		co_return {};
	}

	auto Duel::perform_pending_actions(execution::Context& context, state::reference_slots_type& after_chain) noexcept -> execution::Task<void>
	{
		for (const auto& action: context.pending_actions)
		{
			if (const auto* request = std::get_if<execution::AdditionalNormalSummonRequestAction>(&action))
			{
				co_await perform_normal_summon_request(*request, context, after_chain);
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

	auto Duel::perform_normal_summon_request(
		const execution::AdditionalNormalSummonRequestAction& request,
		execution::Context& context,
		state::reference_slots_type& after_chain
	) noexcept -> execution::Task<void>
	{
		const auto& resolver = executor_.state_resolver();
		const state::Query query{state_};
		state::Modify modify{state_};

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

		const auto zones = query.collect_monster_empty_zone(request.player);
		if (candidates.empty() || zones.empty())
		{
			co_return;
		}

		// 可以召唤,也可以不召唤
		const auto selected = co_await decisions_.ask<execution::CardSelectionDecision>(
			{
					.player = request.player,
					.kind = execution::CardSelectionKind::ORDINARY,
					.min = 0,
					.max = 1,
					.candidates = candidates
			}
		);
		if (selected.size() != 1 || !std::ranges::contains(candidates, *selected.begin()))
		{
			co_return;
		}

		if (request.consume_turn_limit)
		{
			turn_state_.normal_summoned = true;
		}

		// 连锁 1 也在本环选卡,原连锁收尾后才进行召唤
		const auto card = *selected.begin();
		if (!context.has_linked_chain())
		{
			after_chain.push_back(card);
			co_return;
		}

		// 还有前一环待处理:召唤立即成立,成功事件留到整条连锁结束再收集诱发
		const auto from = card.get().placement();

		modify.place(modify.acquire(card), domain::MonsterPlacement{.column = zones.front().column, .position = domain::Position::FACE_UP_ATTACK});
		modify.set_summon_record(modify.acquire(card), resolver.card_subtypes(card), request.player, domain::SummonMethod::NORMAL, from, {});

		context.pending_events.break_effect(context.pending_events.size());
		context.pending_events.emplace_back(domain::EventCode::NORMAL_SUMMON_SUCCESS, card);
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

	auto Duel::direct_attack_allowed(const state::reference_slot_type attacker, const bool opponent_empty) const noexcept -> bool
	{
		return opponent_empty || executor_.state_resolver().can_attack_directly(attacker);
	}

	auto Duel::resolve_attack(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		if (const auto check = target ? can_declare_attack(attacker, *target) : can_declare_direct_attack(attacker);
			!check)
		{
			co_return check;
		}

		state::Modify modify{state_};
		state::Query query{state_};

		modify.mark_attacked(modify.acquire(attacker));

		AttackWindow window
		{
				.attacker = state::CardRelation{attacker},
				.attack =
				{
						.declared_target = target,
						.target = target,
						.opponent_monsters = query.count_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones),
				},
		};

		const execution::EventWindow declared{domain::EventCode::ATTACK_DECLARED, attacker};
		utility::ScopedValue pending{pending_attack_, &window};
		auto opened = co_await open_timing({&declared, 1}, FreeChain::OPPONENT);

		if (const auto interrupted = std::exchange(pending_attack_, nullptr) == nullptr;
			!opened || outcome_.has_value() || interrupted || window.attack.negated)
		{
			co_return opened;
		}

		// 攻击已经中止时不再询问卷回
		// 中止或放弃都不撤销已作出的攻击宣言
		auto continued = co_await replay_attack(attacker, window.attack);
		if (!continued)
		{
			co_return std::unexpected{std::move(continued.error())};
		}
		if (!*continued)
		{
			co_return {};
		}

		co_return co_await resolve_battle(attacker, window.attack.target);
	}

	auto Duel::replay_attack(const state::reference_slot_type attacker, PendingAttack& attack) const noexcept -> execution::Task<result_type<bool>>
	{
		// 效果改换对象本身不引起卷回
		// 改换后再次发生的场面变化还需单独跟踪
		if (attack.target != attack.declared_target)
		{
			co_return true;
		}

		const state::Query query{state_};
		const auto opponents = query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones);
		if (opponents.size() == attack.opponent_monsters)
		{
			if (const auto valid = attack.target.has_value() ? std::ranges::contains(opponents, *attack.target) : direct_attack_allowed(attacker, opponents.empty());
				valid)
			{
				co_return true;
			}
		}

		// 空场时仍可放弃,有直击效果时也可以重新选择场上的怪兽
		std::vector<execution::AttackReplayChoice> candidates{};
		candidates.reserve(opponents.size() + 2);
		candidates.emplace_back(execution::CancelAttack{});
		if (direct_attack_allowed(attacker, opponents.empty()))
		{
			candidates.emplace_back(execution::DirectAttack{});
		}
		for (const auto opponent: opponents)
		{
			candidates.emplace_back(execution::AttackMonster{opponent});
		}

		const auto index = co_await decisions_.ask<execution::AttackReplayDecision>({.player = attacker.get().controller(), .attacker = attacker, .candidates = candidates});
		if (index >= candidates.size())
		{
			co_return fail(domain::RejectReason::INVALID_TARGET, "replay choice out of range");
		}

		co_return std::visit(
			utility::Overloaded
			{
					[](execution::CancelAttack) noexcept -> bool
					{
						return false;
					},
					[&attack](execution::DirectAttack) noexcept -> bool
					{
						attack.target.reset();
						return true;
					},
					[&attack](const execution::AttackMonster& choice) noexcept -> bool
					{
						attack.target = choice.target;
						return true;
					},
			},
			candidates[index]
		);
	}

	auto Duel::resolve_battle(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		battle_ = {};

		// 战斗步骤:开始 -> 战斗 -> 伤害 -> 结束,每段各开时点
		while (true)
		{
			const auto step = battle_.battle_step();

			if (step == domain::BattleStep::DAMAGE)
			{
				if (auto resolved = co_await resolve_damage_steps(attacker, target);
					!resolved)
				{
					co_return resolved;
				}
			}
			else
			{
				const execution::EventWindow window{dsl::PeriodRef{step}, attacker};

				if (auto opened = co_await open_timing({&window, 1});
					!opened)
				{
					co_return opened;
				}
			}

			if (outcome_.has_value() || !battle_.advance_battle_step())
			{
				co_return {};
			}
		}
	}

	auto Duel::resolve_damage_steps(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		std::optional<state::CardRelation> flipped{};
		std::vector<state::CardRelation> destroyed{};
		execution::EventWindowList windows{};
		while (true)
		{
			const auto step = battle_.damage_step();

			// 伤害计算前先翻面,双方可以看到守备怪兽
			// 反转诱发要等到伤害计算后
			if (step == domain::DamageStep::BEFORE_CALCULATION && target.has_value() && state::is_monster_zone(*target) && state::is_face_down(*target))
			{
				state::Modify modify{state_};

				if (modify.change_position(modify.acquire(*target), domain::Position::FACE_UP_DEFENSE))
				{
					flipped.emplace(*target);
				}
			}
			if (step == domain::DamageStep::AFTER_CALCULATION && flipped.has_value() && flipped->related())
			{
				windows.emplace_back(domain::EventCode::FLIP, flipped->card());
			}

			// 计算后时点怪兽仍在场上
			// 伤害步骤结束时才送墓,战破和结束时点的诱发一起建链
			if (step == domain::DamageStep::END)
			{
				apply_battle_destruction(destroyed, windows);
			}

			const execution::EventWindow period{dsl::PeriodRef{step}, attacker};
			windows.emplace_back(period);
			windows.group_from(0);

			if (auto opened = co_await open_timing(windows, FreeChain::TURN_PLAYER);
				!opened || outcome_.has_value())
			{
				co_return opened;
			}

			windows.clear();
			if (step == domain::DamageStep::PERFORM_CALCULATION)
			{
				// 先确定战斗结果,若未决胜,战斗伤害、反转和伤害计算后的诱发在下一轮一起建链
				destroyed = apply_battle_damage(attacker, target, windows);

				if (settle_life_points())
				{
					co_return {};
				}
			}

			if (outcome_.has_value() || !battle_.advance_damage_step())
			{
				co_return {};
			}
		}
	}

	auto Duel::apply_battle_damage(
		const state::reference_slot_type attacker,
		const std::optional<state::reference_slot_type> target,
		execution::EventWindowList& windows
	) noexcept -> std::vector<state::CardRelation>
	{
		// 伤害计算前任一参战怪兽离场,不再计算这次战斗
		if (!state::is_monster_zone(attacker) || (target.has_value() && !state::is_monster_zone(*target)))
		{
			return {};
		}

		state::Modify modify{state_};

		const auto& resolver = executor_.state_resolver();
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

			return {};
		}

		std::vector<state::CardRelation> destroyed{};
		const auto mark_destroyed = [&](const state::reference_slot_type card) noexcept -> void
		{
			if (!resolver.contains_protection(card, domain::Protection::BATTLE))
			{
				destroyed.emplace_back(card);
			}
		};

		const auto& defender = target->get();
		const auto defender_in_attack = state::is_attack(defender);
		const auto defender_value = defender_in_attack ? resolver.attack(defender) : resolver.defense(defender);

		// 攻击力低:攻击方受差值伤害
		if (attacker_attack < defender_value)
		{
			if (defender_in_attack)
			{
				mark_destroyed(attacker);
			}
			battle_damage(attacker_controller, defender_value - attacker_attack);
		}
		else if (attacker_attack > defender_value)
		{
			mark_destroyed(*target);
			if (defender_in_attack)
			{
				battle_damage(defender.controller(), attacker_attack - defender_value);
			}
		}
		else if (defender_in_attack && attacker_attack != 0)
		{
			// 同攻同时判定,其中一方提供的抗性仍然适用
			// 双方都是0攻时不战破
			mark_destroyed(*target);
			mark_destroyed(attacker);
		}

		return destroyed;
	}

	auto Duel::apply_battle_destruction(const std::span<const state::CardRelation> destroyed, execution::EventWindowList& windows) noexcept -> void
	{
		for (state::Modify modify{state_};
		     const auto& relation: destroyed)
		{
			const auto card = relation.card();
			if (!relation.related() || !state::is_monster_zone(card))
			{
				continue;
			}

			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY});

			windows.emplace_back(domain::EventCode::BATTLE_DESTROYED, card);
			windows.emplace_back(domain::EventCode::DESTROYED, card);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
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
				opened = co_await run_chain_window(chain, Priority{domain::opponent_of(chain.back().controller())});
			}
			else if (opened && allow_free_chain)
			{
				const auto holder = mode == FreeChain::OPPONENT ? domain::opponent_of(turn_player) : turn_player;
				opened = co_await run_chain_window(chain, Priority{holder});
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
		if (!chain_window_.has_value())
		{
			return std::nullopt;
		}

		const auto player = chain_window_->priority.holder_player();
		return player;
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

		const auto& resolver = executor_.state_resolver();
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

			const auto* script = executor_.card_set().find_script(*code);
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

				// 墓地只列出明确声明的起动效果,不能从墓地发动魔陷卡本身
				const auto proactive =
						state::zone_of(card) == domain::Zone::GRAVEYARD
							? is_graveyard_ignition(*activated)
							: std::holds_alternative<dsl::CardActivation>(activated->activation) || std::holds_alternative<dsl::Ignition>(activated->activation);

				const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
				const auto phase_choice =
						trigger != nullptr &&
						trigger->optional &&
						can_start_end_phase_effect() &&
						std::ranges::contains(trigger->spec.sources, current_windows_.front().source);
				if (!proactive && !phase_choice)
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
		const auto& resolver = executor_.state_resolver();

		for (const auto card: query.collect_zone_card(actor, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		// 墓地
		for (const auto card: query.collect_zone_card(actor, domain::Zone::GRAVEYARD))
		{
			append(card);
		}

		return entries;
	}

	auto Duel::expand_set_spell_trap() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		const auto& resolver = executor_.state_resolver();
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

	auto Duel::initialize_task() noexcept -> execution::Task<result_type<>>
	{
		if (initialized_)
		{
			co_return fail(domain::RejectReason::ALREADY_PERFORMED, "duel already initialized");
		}

		build_decks();
		draw_initial_hands();

		state::Modify modify{state_};

		modify.set_life_points(domain::Player::FIRST, config_.life_points);
		modify.set_life_points(domain::Player::SECOND, config_.life_points);

		initialized_ = true;

		co_return co_await begin_turn();
	}

	auto Duel::advance_phase_task() noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_advance_phase();
			!check)
		{
			co_return check;
		}

		// 主要阶段和战斗阶段还有主动动作
		// 请求退出即回合玩家放过,对方发动则回到原阶段
		// 抽卡、准备和结束阶段已在阶段窗口询问过双方
		if (domain::is_main_phase(turn_.phase()) || turn_.phase() == domain::Phase::BATTLE)
		{
			Priority priority{turn_.turn_player()};
			priority.pass();

			execution::Chain chain{};
			if (auto resolved = co_await resolve_chain(chain, priority);
				!resolved || !chain.empty())
			{
				co_return resolved;
			}
		}

		if (turn_.advance_phase())
		{
			co_return co_await open_current_phase_window();
		}

		if (auto adjusted = co_await enforce_hand_limit();
			!adjusted || outcome_.has_value())
		{
			co_return adjusted;
		}

		// 已是END:结束回合并开启下一回合
		if (!turn_.end_turn())
		{
			co_return fail(domain::RejectReason::WRONG_PHASE, "cannot end turn");
		}

		co_return co_await begin_turn();
	}

	auto Duel::change_position_task(const state::reference_slot_type card, const domain::Position position) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_change_position(card, position);
			!check)
		{
			co_return check;
		}

		state::Modify modify{state_};

		const auto flipped = modify.change_position(modify.acquire(card), position);

		execution::EventWindowList windows{};
		windows.emplace_back(domain::EventCode::POSITION_CHANGED, card);

		if (flipped)
		{
			windows.emplace_back(domain::EventCode::FLIP, card).same_batch = true;
		}

		co_return co_await open_timing(windows, FreeChain::TURN_PLAYER);
	}

	auto Duel::flip_summon_task(const state::reference_slot_type card) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_flip_summon(card);
			!check)
		{
			co_return check;
		}

		state::Modify modify{state_};

		const auto from = card.get().placement();
		modify.flip_summon(modify.acquire(card));
		co_return co_await finish_summon(card, domain::SummonMethod::FLIP, from);
	}

	auto Duel::activate_task(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> execution::Task<result_type<>>
	{
		// 第一环
		execution::Chain chain{};
		if (auto opened = co_await append_chain_link(chain, source, effect);
			!opened)
		{
			co_return opened;
		}

		co_return co_await resolve_chain(chain, Priority{domain::opponent_of(chain.back().controller())});
	}

	auto Duel::set_spell_trap_task(const state::reference_slot_type card, const domain::Placement placement) noexcept -> execution::Task<result_type<>>
	{
		if (auto check = can_set_spell_trap(card, placement);
			!check)
		{
			co_return check;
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
		co_return co_await open_timing({&window, 1}, FreeChain::TURN_PLAYER);
	}

	Duel::Duel(content::CardSet cards, execution::DecisionDriver decisions, DuelConfig config)
		: config_{std::move(config)},
		  initialized_{false},
		  turn_{config_.first},
		  state_{},
		  random_{config_.seed},
		  decisions_{std::move(decisions)},
		  executor_{state_, random_, decisions_, std::move(cards)},
		  handles_{},
		  pending_attack_{nullptr},
		  turn_state_{},
		  outcome_{std::nullopt} {}

	auto Duel::initialize() noexcept -> result_type<>
	{
		return decisions_.run(initialize_task());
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

		// ---- 连锁 & 优先权窗口 ----
		if (chain_window_.has_value())
		{
			mix(1);

			const auto& chain = chain_window_->chain.get();
			const auto& priority = chain_window_->priority;

			mix(static_cast<std::uint64_t>(chain.size()));
			for (const auto& link: chain)
			{
				mix(static_cast<std::uint64_t>(link.controller()));
				mix(static_cast<std::uint64_t>(link.speed()));
				mix(static_cast<std::uint64_t>(link.effect_ref().code));
				mix(static_cast<std::uint64_t>(link.effect_ref().index));
				mix(link.activation_negated() ? 1ull : 0ull);
				mix(link.effect_negated() ? 1ull : 0ull);
				mix(link.source_relation().related() ? 1ull : 0ull);
				mix_card(std::optional{link.source()});
			}

			mix(static_cast<std::uint64_t>(priority.holder_player()));
			mix(static_cast<std::uint64_t>(priority.holder()));
			mix(priority.both_passed() ? 1ull : 0ull);
		}
		else
		{
			mix(0);
		}

		// ---- 进行中的攻击 ----
		mix(pending_attack_ != nullptr ? 1ull : 0ull);
		if (pending_attack_ != nullptr)
		{
			mix_card(pending_attack_->attacker.card());
			const auto& attack = pending_attack_->attack;
			mix_card(attack.declared_target);
			mix_card(attack.target);
			mix(static_cast<std::uint64_t>(attack.opponent_monsters));
			mix(attack.negated ? 1ull : 0ull);
		}

		// ---- 当前窗口事件 ----
		mix(static_cast<std::uint64_t>(current_windows_.size()));
		for (const auto& window: current_windows_)
		{
			mix(window.chain_link);
			mix(window.same_batch);
			mix(window.current);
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
		const static execution::Chain empty{};
		return chain_window_.has_value() ? chain_window_->chain.get() : empty;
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
		const auto subtypes = resolver.card_subtypes(source);

		return dsl::speed_of(origin_kind, subtypes, activated->activation);
	}

	auto Duel::normal_summon_requirements(const state::reference_slot_type card) const noexcept -> std::vector<NormalSummonRequirement>
	{
		const auto& resolver = executor_.state_resolver();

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
		const auto* script = code.has_value() ? executor_.card_set().find_script(*code) : nullptr;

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

					const auto value = executor_.interpreter().evaluate(*permission->condition, context);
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

		if (chain_window_.has_value())
		{
			return fail(domain::RejectReason::WRONG_PHASE, "cannot advance phase during a chain window");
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

		if (const auto opponent_empty = query.is_zones_empty(domain::opponent_of(turn_.turn_player()), domain::monster_zones);
			!direct_attack_allowed(attacker, opponent_empty))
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

	auto Duel::check_activation(execution::Context& context, const dsl::EffectRef effect) const noexcept -> result_type<domain::EffectSpeed>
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
		const auto source = context.source;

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
		if (const auto from_graveyard = zone == domain::Zone::GRAVEYARD && (is_graveyard_ignition(*activated) || graveyard_trigger);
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

		// 盖放的魔陷必须先发动卡片,已表侧的魔陷只能发动效果
		const auto* card_activation = std::get_if<dsl::CardActivation>(&activated->activation);
		if (domain::backrow_zones.contains(zone) && state::is_face_down(source) != (card_activation != nullptr))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation mode does not match card position");
		}

		// 手牌发动:只有魔法卡的"卡的发动"
		if (from_hand)
		{
			if (!executor_.state_resolver().origin_is_spell_card(source))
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

			if (!spell_activation_placement(source).has_value())
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}
		}
		else if (card_activation != nullptr && domain::backrow_zones.contains(zone) && query.set_this_turn(source))
		{
			// 盖放当回合的限制只适用于陷阱和速攻魔法
			const auto& resolver = executor_.state_resolver();
			if (resolver.origin_is_trap_card(source) || resolver.origin_is_card_subtype(source, domain::CardSubtype::QUICK_PLAY))
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "trap or quick-play spell set this turn cannot be activated");
			}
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
					return speed;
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

		return speed;
	}

	auto Duel::can_activate(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> result_type<>
	{
		execution::Context context{source.get().controller(), source};
		return check_activation(context, effect).transform([](domain::EffectSpeed) noexcept -> void {});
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
		return decisions_.run(advance_phase_task());
	}

	auto Duel::normal_summon(const state::reference_slot_type card, const domain::FieldColumn column, const bool setting) noexcept -> result_type<>
	{
		return decisions_.run(place_normal_summon(card, column, setting, domain::SummonMethod::NORMAL));
	}

	auto Duel::tribute_summon(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const bool setting,
		const std::span<const state::reference_slot_type> tributes
	) noexcept -> result_type<>
	{
		return decisions_.run(place_normal_summon(card, column, setting, domain::SummonMethod::TRIBUTE, tributes));
	}

	auto Duel::change_position(const state::reference_slot_type card, const domain::Position position) noexcept -> result_type<>
	{
		return decisions_.run(change_position_task(card, position));
	}

	auto Duel::flip_summon(const state::reference_slot_type card) noexcept -> result_type<>
	{
		return decisions_.run(flip_summon_task(card));
	}

	auto Duel::declare_direct_attack(const state::reference_slot_type attacker) noexcept -> result_type<>
	{
		return decisions_.run(resolve_attack(attacker, std::nullopt));
	}

	auto Duel::declare_attack(const state::reference_slot_type attacker, const state::reference_slot_type target) noexcept -> result_type<>
	{
		return decisions_.run(resolve_attack(attacker, target));
	}

	auto Duel::activate(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		return decisions_.run(activate_task(source, effect));
	}

	auto Duel::set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) noexcept -> result_type<>
	{
		return decisions_.run(set_spell_trap_task(card, placement));
	}

	auto Duel::catalog() const noexcept -> std::vector<CatalogAction>
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		std::vector<CatalogAction> actions{};

		// 连锁窗口里只能"发动"或放过
		if (chain_window_.has_value())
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
		LIBASSERT_DEBUG_ASSERT(!chain_window_.has_value() && "snapshot requires no chain window");
		LIBASSERT_DEBUG_ASSERT(pending_attack_ == nullptr && "snapshot requires no pending attack");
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
										.permanent_flags = card_state.permanent_flags,
										.turn_flags = card_state.turn_flags,
										.overlays = instance.overlays() | std::views::transform(to_handle) | std::ranges::to<Snapshot::reference_slots_type>(),
										.generation = card_state.generation,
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
										.script_states = [&]() noexcept -> Snapshot::CardState::ScriptStatePerCardList
										{
											Snapshot::CardState::ScriptStatePerCardList script_states{};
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
					.permanent_flags = record.permanent_flags,
					.turn_flags = record.turn_flags,
					.overlays = {},
					.generation = record.generation,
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
					.effect_uses = record.effect_uses,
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
		chain_window_.reset();
		pending_attack_ = nullptr;
		current_windows_.clear();

		initialized_ = true;

		return {};
	}
}
