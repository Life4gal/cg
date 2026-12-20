#include <cg/flow/duel.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/enum.hpp>
#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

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
		if (!selected || selected->empty())
		{
			co_return;
		}

		if (request.consume_turn_limit)
		{
			turn_state_.normal_summoned = true;
		}

		// 连锁 1 也在本环选卡,原连锁收尾后才进行召唤
		const auto card = *selected->begin();
		if (!context.has_linked_chain())
		{
			after_chain.push_back(card);
			co_return;
		}

		// 还有前一环待处理:召唤立即成立,成功事件留到整条连锁结束再收集诱发
		const auto from = card.get().placement();
		if (!co_await place_additional_normal_summon(card, zones))
		{
			co_return;
		}
		modify.set_summon_record(modify.acquire(card), resolver.card_subtypes(card), request.player, domain::SummonMethod::NORMAL, from, {});

		context.pending_events.break_effect(context.pending_events.size());
		context.pending_events.emplace_back(domain::EventCode::NORMAL_SUMMON_SUCCESS, card);
	}

	auto Duel::place_additional_normal_summon(const state::reference_slot_type card, const std::span<const domain::MonsterLocation> zones) noexcept -> execution::Task<bool>
	{
		const auto location = co_await decisions_.ask<execution::MonsterLocationDecision>(
			{
					.player = card.get().controller(),
					.card = execution::Card{card},
					.candidates = zones,
			}
		);
		if (!location)
		{
			co_return false;
		}

		state::Modify modify{state_};
		modify.place(modify.acquire(card), domain::MonsterPlacement{.column = location->column, .position = domain::Position::FACE_UP_ATTACK});
		co_return true;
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
}
