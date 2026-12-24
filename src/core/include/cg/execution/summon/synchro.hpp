#pragma once

#include <algorithm>
#include <optional>
#include <span>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>

#include <cg/execution/summon/extra_summon_field.hpp>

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

	private:
		// 选材顺序以调整开头,非调整按已选集合去重
		[[nodiscard]] constexpr auto prefix_level(const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> std::optional<std::size_t>
		{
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
					return std::nullopt;
				}

				sum += candidate->level;
			}

			return sum;
		}

		// 固定已选前缀
		// 新补的非调整按候选顺序组合,不受此前点选顺序影响
		[[nodiscard]] constexpr auto search_materials(
			const ExtraSummonField& field,
			locations_type& selected,
			const std::size_t sum,
			const std::optional<domain::AnyMonsterLocation> required,
			const std::size_t start
		) const noexcept -> bool
		{
			if (sum >= level)
			{
				return
						sum == level &&
						(!required || std::ranges::contains(selected, *required)) &&
						accepts(selected) &&
						!field.destinations(selected).empty();
			}
			if (max_non_tuners && selected.size() > *max_non_tuners)
			{
				return false;
			}

			if (selected.size() + candidates.size() - start <= min_non_tuners)
			{
				return false;
			}

			for (auto index = start; index < candidates.size(); ++index)
			{
				const auto& next = candidates[index];
				if (next.tuner != selected.empty() || std::ranges::contains(selected, next.location))
				{
					continue;
				}

				selected.push_back(next.location);
				const auto complete = search_materials(
					field,
					selected,
					sum + next.level,
					required,
					next.tuner ? 0 : index + 1
				);
				selected.pop_back();

				if (complete)
				{
					return true;
				}
			}

			return false;
		}

	public:
		// 判断给定的完整素材组,不搜索其他组合
		[[nodiscard]] constexpr auto accepts(const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> bool
		{
			return
					valid_range() &&
					selected.size() > min_non_tuners &&
					(!max_non_tuners || selected.size() - 1 <= *max_non_tuners) &&
					prefix_level(selected) == level;
		}

		// 主动操作与正式待答共用前缀搜索。必含素材可以尚未选入。
		[[nodiscard]] constexpr auto can_complete(
			const ExtraSummonField& field,
			const std::span<const domain::AnyMonsterLocation> prefix,
			const std::optional<domain::AnyMonsterLocation> required = std::nullopt
		) const noexcept -> bool
		{
			const auto sum = prefix_level(prefix);
			if (!valid_range() || !sum)
			{
				return false;
			}

			locations_type selected{prefix.begin(), prefix.end()};
			return search_materials(field, selected, *sum, required, 0);
		}

		[[nodiscard]] constexpr auto operator==(const SynchroRequirement&) const noexcept -> bool = default;
	};

	// 正式选材所需的公开事实,候选顺序同时用于本席答复和权威复核
	class SynchroSelection
	{
	public:
		using indices_type = std::vector<std::size_t>;

		SynchroRequirement requirement;
		ExtraSummonField field;
		std::size_t required;

		[[nodiscard]] constexpr auto operator==(const SynchroSelection&) const noexcept -> bool = default;

		[[nodiscard]] constexpr auto accepts(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			if (!std::ranges::contains(indices, required))
			{
				return false;
			}

			SynchroRequirement::locations_type selected;
			for (const auto index: indices)
			{
				if (index >= requirement.candidates.size())
				{
					return false;
				}

				selected.push_back(requirement.candidates[index].location);
			}

			return requirement.accepts(selected) && !field.destinations(selected).empty();
		}

		[[nodiscard]] constexpr auto can_finish(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			if (required >= requirement.candidates.size())
			{
				return false;
			}

			SynchroRequirement::locations_type selected;
			for (const auto index: indices)
			{
				if (index >= requirement.candidates.size())
				{
					return false;
				}

				selected.push_back(requirement.candidates[index].location);
			}

			return requirement.can_complete(field, selected, requirement.candidates[required].location);
		}
	};
}
