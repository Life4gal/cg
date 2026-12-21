#pragma once

#include <optional>
#include <utility>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

namespace cg::flow
{
	// 按主动轮次或正式待答对应的PlayerView定位,局面更新后同一位置可能已换成另一张卡
	class CardLocation
	{
	public:
		// 共享额外怪兽区为空
		std::optional<domain::Player> player;
		// 区域
		domain::Zone zone;
		// 场上格位使用列,场地魔法区为空
		std::optional<domain::FieldColumn> column;
		// 己方手牌或墓地使用PlayerView::Zone::cards的下标
		std::optional<std::size_t> index;

		[[nodiscard]] constexpr auto is_hand_card() const noexcept -> bool
		{
			return
					zone == domain::Zone::HAND &&
					(player == domain::Player::FIRST || player == domain::Player::SECOND) &&
					!column.has_value() &&
					index.has_value() &&
					std::in_range<domain::HandLocation::size_type>(*index);
		}

		[[nodiscard]] constexpr auto operator==(const CardLocation&) const noexcept -> bool = default;
	};

	class CardLocations : public std::vector<CardLocation>
	{
	public:
		using vector::vector;
	};
}
