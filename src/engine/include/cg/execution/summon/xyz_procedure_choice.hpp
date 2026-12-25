#pragma once

#include <cg/dsl/special_summon_route.hpp>

#include <cg/execution/summon/xyz.hpp>

namespace cg::execution
{
	// 只在权威端保留真实手续引用,本席看到的是依次可选的素材要求
	// TODO: 移动到一个合适的位置
	class XyzProcedureChoice
	{
	public:
		dsl::SummonProcedureRef route;
		XyzSelection selection;
	};
}
