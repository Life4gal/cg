#pragma once

#include <cg/content/card_library.hpp>

namespace cg::content
{
	// 同一环境共享解析规则和定义缓存,每局由 build 得到独立卡集
	class Environment
	{
	public:
		const Vocabulary vocabulary{};
		CardLibrary library{vocabulary};
	};
}
