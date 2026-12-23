#pragma once

#include <algorithm>
#include <optional>
#include <span>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>

namespace cg::execution
{
	// 当前手续只接受己方场上素材,共享格与主区同列也有不同的区域类型
	class SynchroCandidate
	{
	public:
		using level_type = std::underlying_type_t<domain::LevelRank>;

		domain::AnyMonsterLocation location;
		level_type level;
		bool tuner;

		[[nodiscard]] constexpr auto operator==(const SynchroCandidate&) const noexcept -> bool = default;
	};

	// 候选已经通过该目标的逐卡资格检查,服务端可只构造请求涉及的候选
	class SynchroRequirement
	{
	public:
		using level_type = SynchroCandidate::level_type;
		using size_type = domain::DeckLocation::size_type;
		using locations_type = std::vector<domain::AnyMonsterLocation>;

		level_type level;
		size_type min_non_tuners;
		std::optional<size_type> max_non_tuners;
		std::vector<SynchroCandidate> candidates;

		[[nodiscard]] constexpr auto valid_range() const noexcept -> bool
		{
			return level > 0 && min_non_tuners > 0 && (!max_non_tuners.has_value() || min_non_tuners <= *max_non_tuners);
		}

		// 调整固定为首项,后续为无序的非调整组
		[[nodiscard]] constexpr auto accepts(const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> bool
		{
			if (!valid_range() || selected.size() <= min_non_tuners || (max_non_tuners.has_value() && selected.size() - 1 > *max_non_tuners))
			{
				return false;
			}

			std::size_t sum = 0;
			for (auto it = selected.begin(); it != selected.end(); ++it)
			{
				const auto candidate = std::ranges::find(candidates, *it, &SynchroCandidate::location);
				if (
					candidate == candidates.end() ||
					!candidate->level ||
					candidate->tuner != (it == selected.begin()) ||
					std::ranges::find(selected.begin(), it, *it) != it
				)
				{
					return false;
				}

				sum += candidate->level;
			}

			return sum == level;
		}

		[[nodiscard]] constexpr auto operator==(const SynchroRequirement&) const noexcept -> bool = default;
	};

	// 额外卡组的常规同调落点,两个共享格按实际控制者区分
	class ExtraSummonField
	{
	public:
		utility::EnumMask<domain::FieldColumn> main;
		utility::EnumMask<domain::FieldColumn> own_extra;
		utility::EnumMask<domain::FieldColumn> other_extra;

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
