#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/execution/disclosure.hpp>
#include <cg/execution/summon/normal_summon_requirement.hpp>
#include <cg/execution/summon/synchro.hpp>
#include <cg/execution/summon/xyz.hpp>
#include <cg/execution/summon/link.hpp>

#include <cg/flow/card_location.hpp>
#include <cg/flow/outcome.hpp>

namespace cg::flow
{
	// 按单个玩家可见范围过滤后的局面
	// 卡片通过区域顺序或场上格位定位,不含内部句柄
	class PlayerView
	{
	public:
		// 视角可见的一张卡片信息,身份未知时code为空
		class Card
		{
		public:
			// 卡片的固定拥有者
			domain::Player owner;
			// 当前控制者,区域卡片的控制者由规则状态提供
			domain::Player controller;
			// 对当前视角可见的卡密,隐藏卡片仅保留占位
			std::optional<domain::CardCode> code;
			// 场上卡所在列,区域列表中的卡片没有列
			std::optional<domain::FieldColumn> column;
			// 卡片当前表示形式,未知时为空
			std::optional<domain::Position> position;
		};

		// 玩家在一个区域中的数量及视角可识别的卡片列表
		class Zone
		{
		public:
			// 区域所属玩家
			domain::Player player;
			// 区域类型
			domain::Zone zone;
			// 区域总张数,包括未公开卡片
			std::size_t count;
			// 可呈现的卡片条目,不可逐张查看的区域可能只提供数量,部分区域的隐藏卡只提供占位
			std::vector<Card> cards;
		};

		// 素材独立公开,不提供可用于普通选卡的位置
		class Overlay
		{
		public:
			domain::CardCode code;
			domain::Player owner;

			[[nodiscard]] constexpr auto operator==(const Overlay&) const noexcept -> bool = default;
		};

		// 一个场上格位,空格也会出现在视图中
		class FieldSlot
		{
		public:
			// 格位所属玩家,共享额外怪兽区没有单一所属玩家
			std::optional<domain::Player> player;
			// 格位所属区域
			domain::Zone zone;
			// 场上列,场地魔法区不属于任何列
			std::optional<domain::FieldColumn> column;
			// 格位中的卡片,为空表示该格当前空置
			std::optional<Card> card;
			// 按宿主当前持有的顺序向双方公开,即使本席看不到里侧宿主的卡名也能查看素材
			std::vector<Overlay> overlays;
			// 仅表侧怪兽区公开,方向相对于控制者
			utility::EnumMask<domain::LinkMarker> link_marker;
		};

		// 生成本视图时对应的玩家
		domain::Player viewer;
		// 对局是否已完成初始化
		bool initialized;
		// 当前回合编号
		domain::TurnId turn_id;
		// 当前回合玩家
		domain::Player turn_player;
		// 当前阶段
		domain::Phase phase;
		// 双方生命值
		std::array<std::underlying_type_t<domain::AttackDefense>, 2> life_points;
		// 对局结束结果,对局仍在进行时为空
		std::optional<Outcome> outcome;
		// 双方各区域的数量及可见卡片列表
		std::vector<Zone> zones;
		// 双方场地和共享额外怪兽区的完整格位列表
		std::vector<FieldSlot> field;
		// 本次构建中发给该视角的一次性临时展示信息
		execution::DisclosureList disclosures;

		// 只在本视图实际列出的卡片中查找,隐藏的身份仍由Card::code表示
		[[nodiscard]] constexpr auto card_at(const CardLocation& location) const noexcept -> const Card*
		{
			if (location.index)
			{
				if (location.column || !location.player)
				{
					return nullptr;
				}

				const auto zone = std::ranges::find_if(
					zones,
					[&](const Zone& entry) noexcept -> bool
					{
						return entry.player == location.player && entry.zone == location.zone;
					}
				);
				if (zone == zones.end() || *location.index >= zone->cards.size())
				{
					return nullptr;
				}

				return &zone->cards[*location.index];
			}

			const auto slot = std::ranges::find_if(
				field,
				[&](const FieldSlot& entry)
				{
					return entry.zone == location.zone && entry.player == location.player && entry.column == location.column;
				}
			);
			if (slot == field.end() || !slot->card.has_value())
			{
				return nullptr;
			}

			return &*slot->card;
		}

		// 主动路线和正式选材题只允许使用本席场上表侧怪兽的可见事实
		template<typename Candidates, typename LocationOf>
			requires std::is_invocable_r_v<domain::AnyMonsterLocation, LocationOf, typename Candidates::value_type>
		[[nodiscard]] constexpr auto valid_material_candidates(const Candidates& candidates, LocationOf location_of) const noexcept -> bool
		{
			for (auto candidate = candidates.begin(); candidate != candidates.end(); ++candidate)
			{
				const auto& slot = std::invoke(location_of, *candidate);
				const auto location = CardLocation::monster(viewer, slot);
				const auto* material = card_at(location);
				if (
					!location.monster_slot(viewer) ||
					!material ||
					!material->code ||
					material->controller != viewer ||
					(material->position != domain::Position::FACE_UP_ATTACK && material->position != domain::Position::FACE_UP_DEFENSE) ||
					std::ranges::find(candidates.begin(), candidate, slot, location_of) != candidate
				)
				{
					return false;
				}
			}

			return true;
		}

		[[nodiscard]] constexpr auto valid_synchro_candidates(const execution::SynchroRequirement& requirement) const noexcept -> bool
		{
			const auto valid_candidate = [](const execution::SynchroCandidate& candidate) noexcept -> bool
			{
				return candidate.level != 0;
			};

			return
					requirement.valid_range() &&
					std::ranges::all_of(requirement.candidates, valid_candidate) &&
					valid_material_candidates(requirement.candidates, std::mem_fn(&execution::SynchroCandidate::location));
		}

		[[nodiscard]] constexpr auto make_extra_summon_field() const noexcept -> execution::ExtraSummonField
		{
			execution::ExtraSummonField result{};
			for (const auto& slot: field)
			{
				if (!slot.card.has_value() || !slot.column.has_value())
				{
					continue;
				}

				if (slot.zone == domain::Zone::EXTRA_MONSTER)
				{
					auto& columns = slot.card->controller == viewer ? result.own_extra : result.other_extra;
					columns.add_with(*slot.column);
				}
				else if (slot.zone == domain::Zone::MONSTER && slot.player == viewer)
				{
					result.main.add_with(*slot.column);
				}
			}

			return result;
		}

		// 主动连接和正式选材共用当前视图中的占位与公开箭头
		[[nodiscard]] constexpr auto make_link_field() const noexcept -> execution::LinkField
		{
			execution::LinkField result{viewer};
			for (const auto& slot: field)
			{
				if (!slot.card.has_value() || !slot.column.has_value())
				{
					continue;
				}

				const CardLocation location
				{
						.player = slot.player,
						.zone = slot.zone,
						.column = slot.column,
						.index = std::nullopt,
				};
				if (const auto position = location.monster_slot(slot.card->controller);
					position.has_value())
				{
					result.add(*position, slot.card->controller, slot.link_marker);
				}
			}

			return result;
		}
	};
}
