#include <cg/execution/handler.hpp>

#include <algorithm>
#include <ranges>

#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	namespace
	{
		[[nodiscard]] auto selection_kind(const Call& call) noexcept -> CardSelectionKind
		{
			// 权限取自脚本声明的完整范围,不能从筛选后剩下的卡片推断
			const auto players = call.argument<EnumMask>(0)->to<domain::PlayerSelector>();
			const auto zones = call.argument<EnumMask>(1)->to<domain::Zone>();

			if (players == utility::EnumMask{domain::PlayerSelector::SELF})
			{
				if (zones == utility::EnumMask{domain::Zone::DECK})
				{
					return CardSelectionKind::OWN_DECK_SEARCH;
				}
				if (zones == utility::EnumMask{domain::Zone::HAND, domain::Zone::DECK})
				{
					return CardSelectionKind::OWN_HAND_OR_DECK;
				}
			}

			return CardSelectionKind::ORDINARY;
		}

		[[nodiscard]] auto selection_scope(const Call& call, const std::size_t filter_index, const Context& context) noexcept -> std::optional<Group>
		{
			const auto* players = call.argument<EnumMask>(0);
			const auto* zones = call.argument<EnumMask>(1);
			if (players == nullptr || zones == nullptr)
			{
				return std::nullopt;
			}

			auto cards = collect(call.state, players_of(context, *players), zones->to<domain::Zone>());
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
					std::erase(cards.value(), context.source);
				}
			}

			return cards;
		}

		[[nodiscard]] auto candidates_for(const Call& call, const std::size_t filter_index, Context& context) noexcept -> std::optional<Group>
		{
			auto cards = selection_scope(call, filter_index, context);
			if (!cards || call.expressions.get().size() <= filter_index)
			{
				return cards;
			}

			return call.interpreter.get().filter(call.expressions.get()[filter_index], *cards, context);
		}

		class SelectionRange
		{
		public:
			Group::size_type min;
			Group::size_type max;
		};

		[[nodiscard]] auto selection_range(const Call& call) noexcept -> std::optional<SelectionRange>
		{
			const auto* min = call.argument<Integer>(2);
			const auto* max = call.argument<Integer>(3);
			if (min == nullptr || max == nullptr || *min < 0 || *min > *max)
			{
				return std::nullopt;
			}

			return SelectionRange{.min = static_cast<Group::size_type>(*min), .max = static_cast<Group::size_type>(*max)};
		}
	}

	auto selection_options(const Call& call, Context& context) noexcept -> std::optional<CardSelectionOptions>
	{
		const auto range = selection_range(call);
		if (!range)
		{
			return std::nullopt;
		}

		auto candidates = candidates_for(call, 4, context);
		if (!candidates)
		{
			return std::nullopt;
		}

		return CardSelectionOptions{.min = range->min, .max = range->max, .candidates = *std::move(candidates)};
	}

	auto accepts_selection(const Call& call, Context& context, const Group& selected) noexcept -> bool
	{
		const auto range = selection_range(call);
		if (!range || selected.size() < range->min || selected.size() > range->max)
		{
			return false;
		}

		const auto scope = selection_scope(call, 4, context);
		if (!scope || selected.size() > scope->size())
		{
			return false;
		}

		for (auto it = selected.begin(); it != selected.end(); ++it)
		{
			if (!std::ranges::contains(*scope, *it) || std::ranges::find(selected.begin(), it, *it) != it)
			{
				return false;
			}
		}

		if (call.expressions.get().size() <= 4)
		{
			return true;
		}

		const auto filtered = call.interpreter.get().filter(call.expressions.get()[4], selected, context);
		return filtered && filtered->size() == selected.size();
	}

	auto bind_selection(const Call& call, const Context& context, Group selected) noexcept -> Binding
	{
		if (call.primitive == dsl::Primitive::PICK_TARGET && context.mode != InvokeMode::DRY_RUN)
		{
			return Targets{selected};
		}

		if (call.primitive == dsl::Primitive::PICK_RESOLUTION && context.mode == InvokeMode::EXECUTE && !selected.empty())
		{
			if (selection_kind(call) != CardSelectionKind::ORDINARY)
			{
				return DeckSelection{selected, context.controller};
			}
		}

		return Value{std::move(selected)};
	}

	auto players_of(const Context& context, const EnumMask mask) noexcept -> std::vector<domain::Player>
	{
		const auto selectors = mask.to<domain::PlayerSelector>();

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

	auto select(const DecisionDriver& decisions, const InvokeMode mode, const CardSelectionDecision decision) noexcept -> Task<std::optional<Group>>
	{
		const auto candidates = decision.candidates;
		const auto min = decision.min;
		const auto max = decision.max;

		if (min > max || candidates.size() < min)
		{
			co_return std::nullopt;
		}
		if (max == 0 || candidates.empty())
		{
			co_return Group{};
		}

		// 干跑仅检查候选张数,不消耗玩家决策
		if (mode == InvokeMode::DRY_RUN)
		{
			co_return Group{candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(min)};
		}

		co_return co_await decisions.ask(decision);
	}

	auto find_cards(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::FIND_CARDS);

		return candidates_for(call, 2, context);
	}

	auto exists_matching(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EXISTS_MATCHING);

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
			const auto zones = zones_mask->to<domain::Zone>();
			const state::Query query{call.state};

			const auto count = std::ranges::fold_left(
				players,
				Group::size_type{0},
				[&](const Group::size_type total, const domain::Player player) noexcept -> Group::size_type
				{
					return total + query.count_zones_card_controlled(player, zones);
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

	namespace
	{
		template<dsl::Primitive Pick>
		[[nodiscard]] auto do_pick(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
		{
			const auto options = selection_options(call, context);
			if (!options)
			{
				co_return std::nullopt;
			}

			// 结算时可能已无候选,不询问玩家
			// 返回空组后由脚本决定哪些步骤仍可处理
			// - 发动时的代价和对象仍须满足最低张数,玩家的非法答复也不能当成空组
			if constexpr (Pick == dsl::Primitive::PICK_RESOLUTION)
			{
				if (options->candidates.empty() || options->max == 0)
				{
					co_return Group{};
				}
			}

			const CardSelectionDecision decision
			{
					.player = context.controller,
					.kind = selection_kind(call),
					.min = options->min,
					.max = options->max,
					.candidates = options->candidates,
			};
			auto selected = co_await select(call.decisions, context.mode, decision);
			if (!selected.has_value())
			{
				co_return std::nullopt;
			}

			co_return *std::move(selected);
		}
	}

	auto pick_cost(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PICK_COST);

		return do_pick<dsl::Primitive::PICK_COST>(call, context);
	}

	auto pick_resolution(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PICK_RESOLUTION);

		return do_pick<dsl::Primitive::PICK_RESOLUTION>(call, context);
	}

	auto pick_target(const Call& call, Context& context) noexcept -> Task<std::optional<Value>>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PICK_TARGET);

		return do_pick<dsl::Primitive::PICK_TARGET>(call, context);
	}
}
