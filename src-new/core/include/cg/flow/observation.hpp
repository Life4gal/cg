#pragma once

#include <optional>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 权威端用于差分检查的区域计数与场上实例位置,玩家视图由PlayerViewBuilder生成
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
