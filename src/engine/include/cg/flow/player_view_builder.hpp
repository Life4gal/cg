#pragma once

#include <map>
#include <span>

#include <cg/state/card.hpp>
#include <cg/flow/handle.hpp>
#include <cg/flow/player_view.hpp>

namespace cg::flow
{
	class Duel;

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
