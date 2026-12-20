#pragma once

#include <array>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/player.hpp>

namespace cg::flow
{
	// 对局配置:开局前的一次性输入
	class DuelConfig
	{
	public:
		using deck_type = std::vector<domain::CardCode>;
		using decks_type = std::array<deck_type, 2>;

		// 双方卡组(卡密;按给定顺序放进卡组后洗切)
		decks_type decks;
		// 双方额外卡组,开局里侧放置,不参与主卡组洗切和起手抽卡
		decks_type extra_decks;
		// 初始生命值
		std::underlying_type_t<domain::AttackDefense> life_points{8000};
		// 初始手牌张数
		std::uint8_t hand_size{5};
		// 先手玩家
		domain::Player first{domain::Player::FIRST};
		// 随机种子(洗切与后续随机决策)
		std::uint64_t seed{0};
	};
}
