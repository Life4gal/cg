#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <span>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

namespace cg::execution
{
	// 临时场地图
	// 以召唤者为下方,两行主区之间只有第2、4列是共享格
	class LinkField
	{
	public:
		using markers_type = utility::EnumMask<domain::LinkMarker>;
		using locations_type = std::vector<domain::AnyMonsterLocation>;

	private:
		constexpr static auto width = domain::total_field_columns;
		constexpr static auto size = 3 * width;

		using cells_type = std::bitset<size>;

		domain::Player player_;
		cells_type occupied_;
		cells_type own_;
		std::array<markers_type, size> arrows_;

		// 主区从控制者左侧编号,共享格始终从先手左侧编号
		[[nodiscard]] constexpr auto index(const domain::AnyMonsterLocation& slot, const domain::Player controller) const noexcept -> std::size_t
		{
			const auto column = std::to_underlying(*domain::column_of(slot));
			if (std::holds_alternative<domain::ExtraMonsterLocation>(slot))
			{
				if (column != std::to_underlying(domain::FieldColumn::EX1) && column != std::to_underlying(domain::FieldColumn::EX2))
				{
					return size;
				}

				return width + (player_ == domain::Player::FIRST ? column : width - 1 - column);
			}

			return column >= width ? size : (controller == player_ ? column : size - 1 - column);
		}

		[[nodiscard]] constexpr auto points_to(const std::size_t from) const noexcept -> cells_type
		{
			const auto sign = own_[from] ? 1 : -1;

			cells_type result{};
			for (const auto arrow: arrows_[from])
			{
				// 与 LinkMarker 从上方顺时针的八个方向对应
				constexpr std::array dx{0, 1, 1, 1, 0, -1, -1, -1};
				constexpr std::array dy{1, 1, 0, -1, -1, -1, 0, 1};

				const auto direction = std::to_underlying(arrow);
				const auto x = static_cast<int>(from % width) + sign * dx[direction];
				const auto y = static_cast<int>(from / width) + sign * dy[direction];

				if (
					x >= 0 &&
					x < static_cast<int>(width) &&
					y >= 0 &&
					y < 3 &&
					(y != 1 || x == 1 || x == 3)
				)
				{
					result[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] = true;
				}
			}

			return result;
		}

		// 只在试放第二个共享格时检查互指可达性,允许经过对方连接怪兽
		[[nodiscard]] constexpr auto connected(const std::size_t from, const std::size_t to, cells_type& visited) const noexcept -> bool
		{
			visited[from] = true;

			const auto next = points_to(from) & occupied_ & ~visited;
			for (std::size_t i = 0; i < size; ++i)
			{
				if (next[i] && !visited[i] && points_to(i)[from] && (i == to || connected(i, to, visited)))
				{
					return true;
				}
			}

			return false;
		}

	public:
		constexpr explicit LinkField(const domain::Player player) noexcept
			: player_{player} {}

		[[nodiscard]] constexpr auto operator==(const LinkField&) const noexcept -> bool = default;

		// 包括不能作为素材的占位者,仅表侧连接怪兽传入非空箭头
		constexpr auto add(const domain::AnyMonsterLocation& slot, const domain::Player controller, const markers_type markers) noexcept -> void
		{
			const auto i = index(slot, controller);
			if (i == size)
			{
				return;
			}

			occupied_[i] = true;
			own_[i] = controller == player_;
			arrows_[i] = markers;
		}

		[[nodiscard]] constexpr auto material_value(const domain::AnyMonsterLocation& slot) const noexcept -> std::size_t
		{
			const auto i = index(slot, player_);
			return i < size && own_[i] ? std::max(1uz, arrows_[i].size()) : 0;
		}

		[[nodiscard]] constexpr auto destinations(const std::span<const domain::AnyMonsterLocation> removed, const markers_type target) const noexcept -> locations_type
		{
			auto remaining = *this;
			for (const auto& slot: removed)
			{
				const auto i = index(slot, player_);
				if (i == size || !remaining.own_[i])
				{
					return {};
				}

				remaining.occupied_[i] = false;
				remaining.own_[i] = false;
				remaining.arrows_[i] = {};
			}

			cells_type linked{};
			for (std::size_t i = 0; i < size; ++i)
			{
				if (!remaining.arrows_[i].empty())
				{
					linked |= remaining.points_to(i);
				}
			}

			locations_type result{};
			for (const auto column: domain::field_columns)
			{
				const auto i = std::to_underlying(column);
				if (linked[i] && !remaining.occupied_[i])
				{
					result.emplace_back(domain::MonsterLocation{column});
				}
			}

			for (const auto column: domain::extra_columns)
			{
				const auto slot = domain::ExtraMonsterLocation{column};
				const auto i = index(slot, player_);
				if (remaining.occupied_[i])
				{
					continue;
				}

				const auto other = index(domain::ExtraMonsterLocation{column == domain::FieldColumn::EX1 ? domain::FieldColumn::EX2 : domain::FieldColumn::EX1}, player_);
				if (remaining.own_[other])
				{
					// 有己方留场端点时只剩这一格可试放,新怪兽不能反过来开放主区
					remaining.add(slot, player_, target);

					if (cells_type visited{};
						!remaining.connected(other, i, visited))
					{
						continue;
					}
				}

				result.emplace_back(slot);
			}
			return result;
		}
	};

	class LinkRequirement
	{
	public:
		using size_type = domain::DeckLocation::size_type;
		using markers_type = LinkField::markers_type;
		using locations_type = LinkField::locations_type;

		markers_type target;
		size_type min_materials;
		size_type max_materials;
		locations_type candidates;

		[[nodiscard]] constexpr auto operator==(const LinkRequirement&) const noexcept -> bool = default;

		[[nodiscard]] constexpr auto valid_range() const noexcept -> bool
		{
			return min_materials > 0 && min_materials <= max_materials && max_materials <= target.size();
		}

		// 每只恰用一次,合并同组的等价分配,落点由移除整组后的场地图另验
		[[nodiscard]] constexpr auto accepts(const LinkField& field, const std::span<const domain::AnyMonsterLocation> selected) const noexcept -> bool
		{
			if (!valid_range() || selected.size() < min_materials || selected.size() > max_materials)
			{
				return false;
			}

			// 最多八个印刷方向,另留起始和0
			std::bitset<9> sums{1};
			for (auto it = selected.begin(); it != selected.end(); ++it)
			{
				if (!std::ranges::contains(candidates, *it) || std::ranges::find(selected.begin(), it, *it) != it)
				{
					return false;
				}

				const auto value = field.material_value(*it);
				if (!value)
				{
					return false;
				}

				sums = (sums << 1) | (sums << value);
			}

			return sums[target.size()];
		}

		// 至多七格,枚举包含已选项的完整解
		// 回调返回 false 时停止
		template<typename Visitor>
			requires std::is_invocable_r_v<bool, Visitor, std::size_t, locations_type>
		constexpr auto visit_completions(const LinkField& field, const std::size_t selected, Visitor visitor) const noexcept -> void
		{
			if (!valid_range() || candidates.size() > domain::total_field_columns + domain::total_extra_columns)
			{
				return;
			}

			locations_type group{};
			for (auto mask = selected; mask < (1uz << candidates.size()); ++mask)
			{
				if ((mask & selected) != selected)
				{
					continue;
				}

				group.clear();
				for (std::size_t i = 0; i < candidates.size(); ++i)
				{
					if (mask & (1uz << i))
					{
						group.push_back(candidates[i]);
					}
				}

				if (!accepts(field, group))
				{
					continue;
				}

				auto destinations = field.destinations(group, target);
				if (destinations.empty())
				{
					continue;
				}

				if (!std::invoke(visitor, mask, std::move(destinations)))
				{
					return;
				}
			}
		}
	};

	// 正式连接选材的公开事实,候选顺序用于本席答复和权威复核
	class LinkSelection
	{
	public:
		using indices_type = std::vector<std::size_t>;

		LinkRequirement requirement;
		LinkField field;
		std::size_t required;

		[[nodiscard]] constexpr auto operator==(const LinkSelection&) const noexcept -> bool = default;

		[[nodiscard]] constexpr auto accepts(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			if (indices.size() > requirement.max_materials || !std::ranges::contains(indices, required))
			{
				return false;
			}

			LinkRequirement::locations_type selected;
			for (const auto index: indices)
			{
				if (index >= requirement.candidates.size())
				{
					return false;
				}

				selected.push_back(requirement.candidates[index]);
			}

			return requirement.accepts(field, selected) && !field.destinations(selected, requirement.target).empty();
		}

		// 试算可补入必选项,实际答复则必须显式包含它。
		[[nodiscard]] constexpr auto can_finish(const std::span<const std::size_t> indices) const noexcept -> bool
		{
			const auto count = requirement.candidates.size();
			if (required >= count || count > domain::total_field_columns + domain::total_extra_columns)
			{
				return false;
			}

			std::size_t selected = 0;
			for (const auto index: indices)
			{
				if (index >= count || (selected & (1uz << index)))
				{
					return false;
				}
				selected |= 1uz << index;
			}

			bool found = false;
			requirement.visit_completions(
				field,
				selected | (1uz << required),
				[&](std::size_t, const LinkRequirement::locations_type&) noexcept -> bool
				{
					found = true;
					return false;
				}
			);

			return found;
		}
	};
}
