#pragma once

#include <algorithm>
#include <span>
#include <vector>

#include <cg/domain/field.hpp>

namespace cg::execution
{
	// 从额外卡组出场的常规落点,两个共享格按实际控制者区分
	class ExtraSummonField
	{
	public:
		utility::EnumMask<domain::FieldColumn> main;
		utility::EnumMask<domain::FieldColumn> own_extra;
		utility::EnumMask<domain::FieldColumn> other_extra;

		[[nodiscard]] constexpr auto operator==(const ExtraSummonField&) const noexcept -> bool = default;

		[[nodiscard]] constexpr auto destinations(const std::span<const domain::AnyMonsterLocation> removed) const noexcept -> std::vector<domain::AnyMonsterLocation>
		{
			std::vector<domain::AnyMonsterLocation> result{};

			// 主要怪兽区域
			for (const auto column: domain::field_columns)
			{
				if (const domain::AnyMonsterLocation slot = domain::MonsterLocation{column};
					!main.contains(column) || std::ranges::contains(removed, slot))
				{
					result.push_back(slot);
				}
			}

			// 额外怪兽区域
			for (const auto column: domain::extra_columns)
			{
				if (const domain::AnyMonsterLocation slot = domain::ExtraMonsterLocation{column};
					own_extra.contains(column) && !std::ranges::contains(removed, slot))
				{
					return result;
				}
			}
			for (const auto column: domain::extra_columns)
			{
				if (const domain::AnyMonsterLocation slot = domain::ExtraMonsterLocation{column};
					!other_extra.contains(column))
				{
					result.emplace_back(slot);
				}
			}

			return result;
		}
	};
}
