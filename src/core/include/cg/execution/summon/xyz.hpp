#pragma once

#include <algorithm>
#include <span>
#include <vector>

#include <cg/domain/field.hpp>

namespace cg::execution
{
	class XyzRequirement
	{
	public:
		using size_type = domain::DeckLocation::size_type;
		using locations_type = std::vector<domain::AnyMonsterLocation>;

		// false为常规超量,true为叠放超量,所选怪兽可以没有附属素材
		bool overlay;
		// 本次必须直接选中的怪兽数,叠放固定为1,承接的旧素材不计入此数
		size_type count;
		// 己方合格怪兽所在的格位,同列的主怪兽区和额外怪兽区分开计算
		locations_type candidates;

		[[nodiscard]] constexpr auto operator==(const XyzRequirement&) const noexcept -> bool = default;

		// 只检查手续的张数约束,候选不足时手续本身仍然有效
		[[nodiscard]] constexpr auto valid_range() const noexcept -> bool
		{
			return count > 0 && (!overlay || count == 1);
		}

		// 保留已选格位后能否补齐素材,传空集合可判断该路线当前是否可用
		[[nodiscard]] constexpr auto can_complete(const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> bool
		{
			// 两种手续都只用己方场上的怪兽,从不同格位中选足即可,至少有一个素材原格可供落场
			if (!valid_range() || selected.size() > count || candidates.size() < count)
			{
				return false;
			}

			for (auto it = selected.begin(); it != selected.end(); ++it)
			{
				if (!std::ranges::contains(candidates, *it) || std::ranges::find(selected.begin(), it, *it) != it)
				{
					return false;
				}
			}

			return true;
		}

		// 完整提交必须恰好选足,具体落点另由 ExtraSummonField::destinations 核对
		[[nodiscard]] constexpr auto accepts(const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> bool
		{
			return selected.size() == count && can_complete(selected);
		}
	};

	// 正式选材答复只含当前手续的候选下标,主动操作继续按格位校验
	class XyzSelection
	{
	public:
		XyzRequirement requirement;

		[[nodiscard]] constexpr auto operator==(const XyzSelection&) const noexcept -> bool = default;

		[[nodiscard]] constexpr auto can_finish(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			if (indices.size() > requirement.count || !requirement.can_complete({}))
			{
				return false;
			}

			for (auto it = indices.begin(); it != indices.end(); ++it)
			{
				if (*it >= requirement.candidates.size() || std::ranges::find(indices.begin(), it, *it) != it)
				{
					return false;
				}
			}

			return true;
		}

		[[nodiscard]] constexpr auto accepts(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			return indices.size() == requirement.count && can_finish(indices);
		}
	};
}
