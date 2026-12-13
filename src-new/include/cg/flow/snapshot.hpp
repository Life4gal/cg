#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>
#include <map>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>

#include <cg/flow/handle.hpp>
#include <cg/flow/outcome.hpp>

namespace cg::flow
{
	// 对局快照(全量权威状态)
	// - 引擎内部用引用,快照/恢复用Handle:恢复后handle与快照前逐值一致
	// - 恢复保证:卡密/拥有者/控制者/区域/表示/召唤记录/攻击标记/卡组顺序/回合信息
	class Snapshot
	{
	public:
		using reference_slots_type = std::vector<Handle>;

		// state::CardState
		class CardState
		{
		public:
			// 某些结构体理论上可以直接使用state::CardState的定义
			// 但是部分不行,保持一致性,全部重新定义

			class MoveProvenance
			{
			public:
				// 移动前的控制者
				domain::Player controller;
				// 移动原因
				utility::EnumMask<domain::Reason> reason;
				// 移动发生的回合
				domain::TurnId turn_id;
				// 移动前位置
				domain::Placement placement;
				// 导致移动的效果(卡密 + 脚本内下标);非效果导致的移动为空
				std::optional<dsl::EffectRef> effect;
			};

			class SummonRecord
			{
			public:
				// 当前控制者
				domain::Player controller;
				// 召唤方式
				domain::SummonMethod method;
				// 召唤发生的回合
				domain::TurnId turn_id;
				// 召唤前的位置
				domain::Placement from;
				// 召唤使用的素材
				reference_slots_type materials;
			};

			class EffectUse
			{
			public:
				// =======================
				// dsl::EffectRef
				// =======================

				// dsl::EffectRef::code == CardState::code
				// 效果在脚本内的下标
				// 本来可以不保存下标(CardState::effect_uses的索引即为下标),但是卡牌实例创建时不绑定身份,也就不知道卡牌效果
				// 所以目前CardState::effect_uses的元素顺序为记录顺序
				dsl::EffectRef::index_type effect;

				// =======================
				// dsl::UsageRestriction
				// =======================

				// 限制维度(多个维度记录多个使用记录)
				dsl::UsageKind kind;
				// 已使用次数(TURN_* 维度在回合切换时清空;ONCE_* 维度不清)
				dsl::UsageRestriction::size_type count;

				// 使用时的控制者(卡名/决斗维度按玩家算;实例维度不读它)
				domain::Player user;
				// 记录时的表侧存在周期(ONCE_PER_CARD用;代数变了即视为未使用)
				std::uint32_t generation;
			};

			class StateEntry
			{
			public:
				using value_type = std::int64_t;
				using payload_type = std::variant<value_type, Handle>;

				dsl::StateKey key;
				dsl::StateLifetime lifetime;

				payload_type payload;
			};

			// 卡密;空 = 该视角下不可知(里侧卡)
			std::optional<domain::CardCode> code;

			// 拥有者
			domain::Player owner;
			// 控制者
			domain::Player controller;
			// 当前位置
			domain::Placement placement;

			// 当前持有的超量素材
			reference_slots_type overlays;

			// 表侧存在周期:离场或翻里侧时递增
			// 用于 dsl::UsageKind::ONCE_PER_CARD 的限制;控制权转移不改变该值
			// 类型为 flow::Duel::UsageOncePerCard::generation_type
			std::uint32_t face_up_generation;

			// 持续的状态标记
			utility::EnumMask<state::PermanentFlag> permanent_flags;
			// 本回合的状态标记
			utility::EnumMask<state::TurnFlag> turn_flags;

			// 最近一次移动前的快照
			MoveProvenance move_provenance;
			// 最近一次召唤的记录
			SummonRecord summon_record;
			// 各效果的使用记录
			std::vector<EffectUse> effect_uses;
			// 脚本私有状态
			std::vector<StateEntry> states;
		};

		// state::PlayerBoard
		class PlayerBoard
		{
		public:
			// 生命值
			std::underlying_type_t<domain::AttackDefense> life_points;

			// 卡组需要保证顺序一致
			reference_slots_type deck_zones;
			// 其他区域无需特别保存,因为这些区域的卡牌顺序无所谓,直接按位置恢复即可
		};

		// 随机数源当前状态
		// std::ostringstream << engine
		// std::istringstream >> engine
		std::string random_sequence;

		// =============
		// flow::Turn
		// =============

		// 当前回合ID
		domain::TurnId turn_id;
		// 当前回合玩家
		domain::Player turn_player;
		// 当前所处阶段
		domain::Phase phase;

		// =============
		// flow::Battle
		// =============

		// 当前战斗步骤
		domain::BattleStep battle_step;
		// 当前伤害步骤(仅在战斗步骤为 DAMAGE 时有效)
		domain::DamageStep damage_step;

		// =============
		// flow::Duel
		// =============

		// 当前回合是否已进行通常召唤
		bool normal_summoned;
		// 胜负(已结束时保留,否则恢复会把结束的对局救活)
		std::optional<Outcome> outcome;

		// =============
		// state::State
		// =============

		// 双方玩家面板
		std::array<PlayerBoard, 2> player_boards;
		// 所有卡牌实例(直接按卡牌实例位置恢复即可)
		// 包含:
		// 主要怪兽区
		// 魔陷区
		// 场地魔法区
		// 卡组
		// 额外卡组
		// 手牌
		// 墓地
		// 除外区
		// 额外怪兽区
		std::map<Handle, CardState> cards;
		// 未知信息
		state::HiddenData hidden_data;
	};
}
