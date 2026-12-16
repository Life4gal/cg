#pragma once

#include <cg/utility/enum.hpp>

#include <cg/domain/player.hpp>
#include <cg/domain/win.hpp>

namespace cg::execution
{
	enum class StatementFlow : std::uint8_t
	{
		CONTINUE,
		RETURN,
	};

	// 解释器将本次处理产生的败方交给流程层,由Duel记录最终胜负
	class Resolution
	{
	public:
		// 空集表示本次处理未决胜,双方同时败北则为平局
		utility::EnumMask<domain::Player> losers;
		// 仅当losers非空时有意义
		domain::WinReason reason;
	};

	// 控制流与胜负相互独立:Guard可以正常返回,抽卡不足仍可按实抽数继续处理
	class StatementResult
	{
	public:
		StatementFlow flow;
		Resolution resolution;

		StatementResult(const StatementFlow flow, const Resolution resolution) noexcept
			: flow{flow},
			  resolution{resolution} {}

		StatementResult() noexcept
			: StatementResult{StatementFlow::CONTINUE, {}} {}

		// 同一段只支持一种败因,无法合并时交由调用方报告结算错误
		[[nodiscard]] auto append(const StatementResult& next) noexcept -> bool;
	};
}
