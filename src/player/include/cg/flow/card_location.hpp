#pragma once

#include <algorithm>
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
		// 己方手牌、额外卡组或墓地使用PlayerView::Zone::cards的下标
		std::optional<std::size_t> index;

		[[nodiscard]] constexpr static auto monster(const domain::Player side, const domain::AnyMonsterLocation& slot) noexcept -> CardLocation
		{
			const auto zone = domain::zone_of(slot);
			return
			{
					.player = zone == domain::Zone::MONSTER ? std::optional{side} : std::nullopt,
					.zone = zone,
					.column = domain::column_of(slot),
					.index = std::nullopt
			};
		}

		[[nodiscard]] constexpr auto is_hand_card() const noexcept -> bool
		{
			return
					zone == domain::Zone::HAND &&
					(player == domain::Player::FIRST || player == domain::Player::SECOND) &&
					!column.has_value() &&
					index.has_value() &&
					std::in_range<domain::HandLocation::size_type>(*index);
		}

		[[nodiscard]] constexpr auto is_extra_deck_card() const noexcept -> bool
		{
			return
					zone == domain::Zone::EXTRA_DECK &&
					(player == domain::Player::FIRST || player == domain::Player::SECOND) &&
					!column.has_value() &&
					index.has_value() &&
					std::in_range<domain::ExtraDeckLocation::size_type>(*index);
		}

		// 将己方主区或共享格转成带区域的落点,共享格控制者另查当前局面
		[[nodiscard]] constexpr auto monster_slot(const domain::Player side) const noexcept -> std::optional<domain::AnyMonsterLocation>
		{
			if (!index.has_value() && column.has_value())
			{
				// 场上区域

				// 如果是主要怪兽区域
				// 必须是属于玩家的
				// 必须是正确的列
				if (
					zone == domain::Zone::MONSTER &&
					player == side &&
					std::ranges::contains(domain::field_columns, *column)
				)
				{
					return domain::MonsterLocation{*column};
				}

				// 如果是额外怪兽区域
				// 必须是没有玩家占用
				// 必须是正确的列
				if (
					zone == domain::Zone::EXTRA_MONSTER &&
					!player.has_value() &&
					std::ranges::contains(domain::extra_columns, *column)
				)
				{
					return domain::ExtraMonsterLocation{*column};
				}
			}

			return std::nullopt;
		}

		[[nodiscard]] constexpr auto operator==(const CardLocation&) const noexcept -> bool = default;
	};

	class CardLocations : public std::vector<CardLocation>
	{
	public:
		using vector::vector;
	};
}
