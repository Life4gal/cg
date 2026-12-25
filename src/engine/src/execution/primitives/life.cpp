#include <cg/execution/handler.hpp>

#include <cg/state/query.hpp>
#include <cg/state/modify.hpp>
#include <cg/execution/context.hpp>

#include <libassert/assert.hpp>

namespace cg::execution::primitives
{
	auto effect_damage(const Call& call, Context& context, StatementResult& result) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::EFFECT_DAMAGE);

		const state::Query query{call.state};
		state::Modify modify{call.state};

		const auto* players_mask = call.argument<EnumMask>(0);
		const auto* amount = call.argument<Integer>(1);
		if (players_mask == nullptr || amount == nullptr)
		{
			return std::nullopt;
		}

		const auto players = players_of(context, *players_mask);
		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto player: players)
		{
			modify.change_life_points(player, -value);

			context.pending_events.emplace_back(domain::EventCode::EFFECT_DAMAGE, context.source, player, value);
		}

		// 同一次效果伤害先处理所有玩家,双方LP同时归零时保留双方败北的结果
		if (const auto losers = query.players_without_life_points();
			!losers.empty())
		{
			result = {StatementFlow::RETURN, {.losers = losers, .reason = domain::WinReason::LIFE_POINTS}};
		}

		return Void{};
	}

	auto recover_life(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::RECOVER_LIFE);

		state::Modify modify{call.state};

		const auto* players_mask = call.argument<EnumMask>(0);
		const auto* amount = call.argument<Integer>(1);
		if (players_mask == nullptr || amount == nullptr)
		{
			return std::nullopt;
		}

		const auto players = players_of(context, *players_mask);
		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		for (const auto player: players)
		{
			modify.change_life_points(player, value);

			context.pending_events.emplace_back(domain::EventCode::RECOVERED, context.source, player, value);
		}

		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto pay_life(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PAY_LIFE);

		const state::Query query{call.state};
		state::Modify modify{call.state};

		const auto* amount = call.argument<Integer>(0);
		if (amount == nullptr)
		{
			return std::nullopt;
		}

		const auto value = static_cast<std::underlying_type_t<domain::AttackDefense>>(*amount);
		if (value < 0 || query.life_points(context.controller) < value)
		{
			return std::nullopt;
		}

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.change_life_points(context.controller, -value);
		return Void{};
	}

	// ReSharper disable once CppParameterMayBeConstPtrOrRef
	auto pay_half_life(const Call& call, Context& context) noexcept -> std::optional<Value>
	{
		LIBASSERT_DEBUG_ASSERT(call.primitive == dsl::Primitive::PAY_HALF_LIFE);

		const state::Query query{call.state};
		state::Modify modify{call.state};

		const auto life = query.life_points(context.controller);
		// 支付一半时对剩余 LP 四舍五入,如 125 支付 62 后剩 63
		const auto amount = life / 2;

		// 干跑:校验已过,不落地副作用
		if (context.mode == InvokeMode::DRY_RUN)
		{
			return Void{};
		}

		modify.change_life_points(context.controller, -amount);

		return Void{};
	}
}
