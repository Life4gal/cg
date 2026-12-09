#pragma once

#include <array>
#include <optional>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>

#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 对局快照(全量权威状态)
	// - 引擎内部用引用,快照/恢复用Handle:恢复后handle与快照前逐值一致
	// - 恢复保证:卡密/拥有者/控制者/区域/表示/召唤记录/攻击标记/卡组顺序/回合信息
	class Snapshot
	{
	public:
		// 一张卡的状态
		class Card
		{
		public:
			class SummonInfo
			{
			public:
				domain::TurnId turn;
				domain::SummonMethod method;
				domain::Placement from;

				// 召唤素材(解放/融合/仪式等;不恢复=读素材的效果判错)
				std::vector<Handle> materials;
			};

			class AttackInfo
			{
			public:
				domain::TurnId turn;
			};

			Handle handle;

			domain::Player owner;
			std::optional<domain::CardCode> code;
			domain::Placement placement;
			domain::Player controller;

			// 召唤记录(仅"完成过召唤"的卡)
			std::optional<SummonInfo> summon_info;

			// 已宣言攻击的回合
			std::optional<AttackInfo> attacked_info;
		};

		// 一个区域的顺序(仅卡组顺序需要精确恢复)
		class Zone
		{
		public:
			domain::Player player;
			domain::Zone zone;

			std::vector<Handle> cards;
		};

		domain::TurnId turn_id;
		domain::Player turn_player;
		domain::Phase phase;

		std::array<std::underlying_type_t<domain::AttackDefense>, 2> life_points;

		// 回合内状态
		bool drew_in_draw_phase;
		bool normal_summoned;

		// 全部实例
		std::vector<Card> cards;
		// 区域顺序(当前只有DECK需要)
		std::vector<Zone> zones;
	};
}
