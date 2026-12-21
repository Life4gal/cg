#pragma once

#include <algorithm>
#include <compare>
#include <optional>
#include <span>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>

namespace cg::execution
{
	// 按召唤玩家的视角描述已选祭品,无需知道卡片身份
	class NormalSummonTribute
	{
	public:
		// 双方主怪兽区和共享额外怪兽区
		constexpr static auto max_count = 2 * domain::total_field_columns + domain::total_extra_columns;

		domain::RelativePlayer controller;
		domain::Zone zone;
		std::optional<domain::FieldColumn> column;

		[[nodiscard]] constexpr auto source() const noexcept -> std::optional<domain::SummonMaterialSource>
		{
			const auto main = zone == domain::Zone::MONSTER && column.has_value() && std::ranges::contains(domain::field_columns, *column);
			const auto extra = zone == domain::Zone::EXTRA_MONSTER && column.has_value() && std::ranges::contains(domain::extra_columns, *column);

			if (!main && !extra)
			{
				return std::nullopt;
			}

			return controller == domain::RelativePlayer::SELF
				       ? domain::SummonMaterialSource::FIELD
				       : domain::SummonMaterialSource::OPPONENT_FIELD;
		}

		// 只有己方主怪兽区的祭品能腾出落点
		[[nodiscard]] constexpr auto released_column() const noexcept -> std::optional<domain::FieldColumn>
		{
			return controller == domain::RelativePlayer::SELF && zone == domain::Zone::MONSTER ? column : std::nullopt;
		}

		// 与主动操作目录的祭品顺序一致
		[[nodiscard]] constexpr auto operator<=>(const NormalSummonTribute&) const noexcept -> auto = default;
	};

	// 一次通常召唤的要求(规则基线 + 效果放宽之后的产物)
	// - 按原本等级确定基线,合并许可拓宽的来源,每种可用祭品数保留一条
	class NormalSummonRequirement
	{
	public:
		// dsl::MaterialSpec::size_type
		using size_type = domain::DeckLocation::size_type;

		// 祭品数(0 = 直接通常召唤/盖放)
		size_type tributes;
		// 可用的祭品来源
		utility::EnumMask<domain::SummonMaterialSource> sources;

		[[nodiscard]] constexpr auto accepts(const std::span<const NormalSummonTribute> selected) const noexcept -> bool
		{
			if (selected.size() != tributes)
			{
				return false;
			}

			for (std::size_t index = 0; index < selected.size(); ++index)
			{
				if (const auto source = selected[index].source();
					!source.has_value() || !sources.contains(*source) || std::ranges::contains(selected.first(index), selected[index]))
				{
					return false;
				}
			}
			return true;
		}

		[[nodiscard]] constexpr auto operator==(const NormalSummonRequirement&) const noexcept -> bool = default;
	};

	class NormalSummonRequirementList : public std::vector<NormalSummonRequirement>
	{
	public:
		using vector::vector;
	};

	[[nodiscard]] constexpr auto can_place_normal_summon(
		const domain::FieldColumn column,
		const bool occupied,
		const std::span<const NormalSummonTribute> tributes
	) noexcept -> bool
	{
		return
				std::ranges::contains(domain::field_columns, column) &&
				(
					!occupied ||
					std::ranges::contains(tributes, std::optional{column}, &NormalSummonTribute::released_column)
				);
	}
}
