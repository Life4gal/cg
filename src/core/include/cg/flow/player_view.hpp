#pragma once

#include <array>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/card.hpp>

#include <cg/execution/disclosure.hpp>

#include <cg/flow/handle.hpp>
#include <cg/flow/outcome.hpp>

namespace cg::flow
{
	class Duel;

	// 按单个玩家可见范围过滤后的局面
	// 卡片通过区域顺序或场上格位定位,不含内部句柄
	class PlayerView
	{
	public:
		// 视角可见的一张卡片信息,身份未知时code为空
		class Card
		{
		public:
			// 卡片的固定拥有者
			domain::Player owner;
			// 当前控制者,区域卡片的控制者由规则状态提供
			domain::Player controller;
			// 对当前视角可见的卡密,隐藏卡片仅保留占位
			std::optional<domain::CardCode> code;
			// 场上卡所在列,区域列表中的卡片没有列
			std::optional<domain::FieldColumn> column;
			// 卡片当前表示形式,未知时为空
			std::optional<domain::Position> position;
		};

		// 玩家在一个区域中的数量及视角可识别的卡片列表
		class Zone
		{
		public:
			// 区域所属玩家
			domain::Player player;
			// 区域类型
			domain::Zone zone;
			// 区域总张数,包括未公开卡片
			std::size_t count;
			// 可呈现的卡片条目,不可逐张查看的区域可能只提供数量,部分区域的隐藏卡只提供占位
			std::vector<Card> cards;
		};

		// 一个场上格位,空格也会出现在视图中
		class FieldSlot
		{
		public:
			// 格位所属玩家,共享额外怪兽区没有单一所属玩家
			std::optional<domain::Player> player;
			// 格位所属区域
			domain::Zone zone;
			// 场上列,场地魔法区不属于任何列
			std::optional<domain::FieldColumn> column;
			// 格位中的卡片,为空表示该格当前空置
			std::optional<Card> card;
		};

		// 生成本视图时对应的玩家
		domain::Player viewer;
		// 对局是否已完成初始化
		bool initialized;
		// 当前回合编号
		domain::TurnId turn_id;
		// 当前回合玩家
		domain::Player turn_player;
		// 当前阶段
		domain::Phase phase;
		// 双方生命值
		std::array<std::underlying_type_t<domain::AttackDefense>, 2> life_points;
		// 对局结束结果,对局仍在进行时为空
		std::optional<Outcome> outcome;
		// 双方各区域的数量及可见卡片列表
		std::vector<Zone> zones;
		// 双方场地和共享额外怪兽区的完整格位列表
		std::vector<FieldSlot> field;
		// 本次构建中发给该视角的一次性临时展示信息
		execution::DisclosureList disclosures;
	};

	// 每个玩家各自持有一个构建器
	// 必须在每次动作后更新,才能识别场上位置变化
	class PlayerViewBuilder
	{
		// 某张曾公开的场上卡片在本视角中的身份记忆
		class KnownCard
		{
		public:
			// 最近一次可见时确认的卡密
			domain::CardCode code;
			// 最近一次可见时的控制者
			domain::Player controller;
			// 最近一次可见时所在区域
			domain::Zone zone;
			// 最近一次可见时所在列,场地魔法区为空
			std::optional<domain::FieldColumn> column;
			// 最近一次可见时的规则关联代次,用于识别跨区域移动
			state::CardRelation::generation_type generation;
			// 最近一次移动时记录的来源和位置快照,辅助判断身份记忆是否仍有效
			state::MoveProvenance move_provenance;
		};

		// 此构建器服务的玩家视角
		domain::Player viewer_;
		// 以内部句柄索引的已知场上卡身份,句柄不会写入PlayerView
		std::map<Handle, KnownCard> known_field_cards_;

	public:
		// 创建指定玩家的独立视图构建器
		explicit PlayerViewBuilder(domain::Player viewer) noexcept;

		[[nodiscard]] auto viewer() const noexcept -> domain::Player;

		// 构建当前视图并更新场上身份记忆,仅将viewer可见的disclosures放入结果
		[[nodiscard]] auto build(const Duel& duel, std::span<const execution::Disclosure> disclosures = {}) noexcept -> PlayerView;
		// 清除历史身份记忆,切换对局或恢复到另一条状态线后调用
		auto reset() noexcept -> void;
	};
}
