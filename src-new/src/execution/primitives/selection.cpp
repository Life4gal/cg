#include <cg/execution/primitive/handler.hpp>

#include <algorithm>
#include <ranges>

#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>

namespace cg::execution::primitives
{
	auto players_of(const Context& context, const EnumMask mask) noexcept -> std::vector<domain::Player>
	{
		const auto selectors = to_enum_mask<domain::PlayerSelector>(mask);

		std::vector<domain::Player> players{};
		if (selectors.contains(domain::PlayerSelector::SELF))
		{
			players.push_back(context.controller);
		}
		if (selectors.contains(domain::PlayerSelector::OPPONENT))
		{
			players.push_back(domain::opponent_of(context.controller));
		}

		// 事件玩家:事件窗口显式记录的关联玩家(如 BATTLE_DAMAGE 的受伤方)
		if (selectors.contains(domain::PlayerSelector::EVENT_PLAYER) &&
		    context.event.has_value() &&
		    context.event->payload.player.has_value())
		{
			players.push_back(*context.event->payload.player);
		}

		// 触发玩家:触发源卡当时的控制者;没有触发源卡时退回事件玩家
		if (selectors.contains(domain::PlayerSelector::TRIGGERING_PLAYER) &&
		    context.event.has_value())
		{
			if (const auto* card = context.event->payload.sole_card();
				card != nullptr)
			{
				players.push_back(card->controller());
			}
			else if (context.event->payload.player.has_value())
			{
				players.push_back(*context.event->payload.player);
			}
		}

		// TODO: REASON_PLAYER -- 需要"导致移动的玩家",当前 EventWindow 只记录原因枚举与效果引用,
		// 没有记录原因来源方;等流程层补齐该字段后再实现(不要用控制者猜测)

		// 多个 selector 可能指向同一玩家:去重,避免重复收集导致候选重复
		std::ranges::sort(players);
		const auto r = std::ranges::unique(players);
		players.erase(r.begin(), players.end());

		return players;
	}

	auto collect(const state::State& state, const std::span<const domain::Player> players, const utility::EnumMask<domain::Zone> zones) noexcept -> Group
	{
		const state::Query query{state};

		Group result{};

		for (const auto player: players)
		{
			for (const auto& card: query.collect_zones_card(player, zones))
			{
				result.push_back(card);
			}
		}

		return result;
	}

	auto select(
		const DecisionDriver& decisions,
		const Context& context,
		const Group& candidates,
		const std::size_t min,
		const std::size_t max,
		const CardSelectionKind kind
	) noexcept -> Task<std::optional<Group>>
	{
		if (min > max || candidates.size() < min)
		{
			co_return std::nullopt;
		}

		if (max == 0 || candidates.empty())
		{
			co_return Group{};
		}

		// 干跑仅检查候选张数,不消耗玩家决策
		if (context.mode == InvokeMode::DRY_RUN)
		{
			co_return Group{candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(min)};
		}

		// 引擎不自动决策:必须由外部提供选择
		auto selected = co_await decisions.ask<CardSelectionDecision>({.player = context.controller, .kind = kind, .min = min, .max = max, .candidates = candidates});
		if (selected.size() < min || selected.size() > max)
		{
			co_return std::nullopt;
		}

		Group result{};
		result.reserve(selected.size());
		for (const auto card: selected)
		{
			if (!std::ranges::contains(candidates, card) || std::ranges::contains(result, card))
			{
				co_return std::nullopt;
			}

			result.push_back(card);
		}

		co_return result;
	}

	namespace
	{
		[[nodiscard]] auto candidates_for(const Call& call, const std::size_t filter_index, Context& context) noexcept -> std::optional<Group>
		{
			const auto* players = call.argument<EnumMask>(0);
			const auto* zones = call.argument<EnumMask>(1);
			if (players == nullptr || zones == nullptr)
			{
				return std::nullopt;
			}

			auto cards = collect(call.state, players_of(context, *players), to_enum_mask<domain::Zone>(*zones));
			if (call.expressions.get().size() <= filter_index)
			{
				return cards;
			}

			// 先排除本次发动的来源实例,同名的其他卡仍参与条件检查和取对象
			if (call.expressions.get().size() > filter_index + 1)
			{
				const auto* exclude = call.argument<Boolean>(filter_index + 1);
				if (exclude == nullptr)
				{
					return std::nullopt;
				}
				if (*exclude)
				{
					std::erase(static_cast<Group::value_type&>(cards), context.source);
				}
			}
			return call.interpreter.get().filter(call.expressions.get()[filter_index], cards, context);
		}
	}

	auto find_cards(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		return candidates_for(call, 2, context);
	}

	auto exists_matching(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		const auto* min = call.argument<Integer>(2);
		if (min == nullptr || *min < 0)
		{
			return std::nullopt;
		}

		const auto required = static_cast<Group::size_type>(*min);
		// 无filter时只关心张数(如发动抽二魔法前检查卡组余量),无需收集所有实例
		if (call.expressions.get().size() == 3)
		{
			const auto* players_mask = call.argument<EnumMask>(0);
			const auto* zones_mask = call.argument<EnumMask>(1);
			if (players_mask == nullptr || zones_mask == nullptr)
			{
				return std::nullopt;
			}
			const auto players = players_of(context, *players_mask);
			const auto zones = to_enum_mask<domain::Zone>(*zones_mask);
			const state::Query query{call.state};

			const auto count = std::ranges::fold_left(
				players,
				Group::size_type{0},
				[&](const Group::size_type total, const domain::Player player) noexcept -> Group::size_type
				{
					return total + query.count_zones_card(player, zones);
				}
			);

			return Boolean{count >= required};
		}

		const auto filtered = candidates_for(call, 3, context);
		if (!filtered.has_value())
		{
			return std::nullopt;
		}

		return Boolean{filtered->size() >= required};
	}

	auto pick(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		const auto* min = call.argument<Integer>(2);
		const auto* max = call.argument<Integer>(3);
		if (min == nullptr || max == nullptr || *min < 0 || *min > *max)
		{
			co_return std::nullopt;
		}

		const auto candidates = candidates_for(call, 4, context);
		if (!candidates)
		{
			co_return std::nullopt;
		}

		// 结算时可能已无候选,不询问玩家
		// 返回空组后由脚本决定哪些步骤仍可处理
		// - 发动时的代价和对象仍须满足最低张数,玩家的非法答复也不能当成空组
		if (call.primitive == dsl::Primitive::PICK_RESOLUTION && (candidates->empty() || *max == 0))
		{
			co_return Group{};
		}

		// candidates_for已校验玩家和区域参数,只对明确从己方整个牌组筛选的选择开放检索视图
		const auto players = to_enum_mask<domain::PlayerSelector>(*call.argument<EnumMask>(0));
		const auto zones = to_enum_mask<domain::Zone>(*call.argument<EnumMask>(1));
		const auto search = players == utility::EnumMask{domain::PlayerSelector::SELF} && zones == utility::EnumMask{domain::Zone::DECK};
		const auto kind = search ? CardSelectionKind::OWN_DECK_SEARCH : CardSelectionKind::ORDINARY;

		auto selected = co_await select(call.decisions, context, *candidates, static_cast<std::size_t>(*min), static_cast<std::size_t>(*max), kind);
		if (!selected.has_value())
		{
			co_return std::nullopt;
		}

		co_return *std::move(selected);
	}
}
