#pragma once

#include <expected>
#include <string>

#include <cg/domain/reject_reason.hpp>

namespace cg::flow
{
	// 规则拒绝或执行诊断
	// - reason 面向玩家/客户端(可用于提示与统计)
	// - detail 只用于诊断/日志,不参与判定
	class Rejection
	{
	public:
		domain::RejectReason reason;
		std::string detail;
	};

	// 动作结果:成功(T)/被拒绝
	template<typename T = void>
	using result_type = std::expected<T, Rejection>;

	[[nodiscard]] constexpr auto fail(const domain::RejectReason reason, std::string detail) -> result_type<>::unexpected_type
	{
		return std::unexpected{Rejection{.reason = reason, .detail = std::move(detail)}};
	}
}
