#pragma once

#include <vector>

#include <cg/utility/enum.hpp>

#include <cg/domain/card.hpp>
#include <cg/domain/player.hpp>

namespace cg::execution
{
	// 本次规则执行向指定玩家展示的一组卡牌
	class Disclosure
	{
	public:
		utility::EnumMask<domain::Player> viewers;
		std::vector<domain::CardCode> cards;
	};

	class DisclosureList : public std::vector<Disclosure>
	{
	public:
		using vector::vector;
	};
}
