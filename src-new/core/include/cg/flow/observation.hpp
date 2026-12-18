#pragma once

#include <optional>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 公共投影:任何一方都能看到的公共信息 + hash
	// - 用于失步检测与差分测试;不含隐藏身份/手牌内容
	// - viewer只影响"可见卡是否带卡密",最小切片先只记录公共部分
	class Projection
	{
	public:
		// 区域张数
		class ZoneCount
		{
		public:
			domain::Player player;
			domain::Zone zone;
			std::size_t count;
		};

		// 场上可见卡(位置公开)
		class VisibleCard
		{
		public:
			Handle handle;

			domain::Zone zone;
			domain::Player controller;
			std::optional<domain::FieldColumn> column;
			std::optional<domain::Position> position;
		};

		domain::TurnId turn_id;
		domain::Player turn_player;
		domain::Phase phase;

		std::vector<ZoneCount> counts;
		std::vector<VisibleCard> visible;
		// 投影指纹(对上述字段做 FNV-1a)
		std::uint64_t hash;
	};
}
