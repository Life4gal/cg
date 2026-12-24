#pragma once

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

#include <cg/dsl/special_summon_route.hpp>

#include <cg/execution/summon/normal_summon_requirement.hpp>
#include <cg/execution/summon/synchro.hpp>
#include <cg/execution/summon/xyz.hpp>
#include <cg/execution/summon/link.hpp>

#include <cg/flow/input_id.hpp>
#include <cg/flow/player_action.hpp>
#include <cg/flow/player_view.hpp>

namespace cg::flow
{
	[[nodiscard]] constexpr auto extra_summon_field(const PlayerView& view) noexcept -> execution::ExtraSummonField
	{
		execution::ExtraSummonField occupied{};
		for (const auto& slot: view.field)
		{
			if (!slot.card || !slot.column)
			{
				continue;
			}

			if (slot.zone == domain::Zone::EXTRA_MONSTER)
			{
				auto& columns = slot.card->controller == view.viewer ? occupied.own_extra : occupied.other_extra;
				columns.add_with(*slot.column);
			}
			else if (slot.zone == domain::Zone::MONSTER && slot.player == view.viewer)
			{
				occupied.main.add_with(*slot.column);
			}
		}

		return occupied;
	}

	// 主动路线和正式选材题只允许使用本席场上表侧怪兽的可见事实
	template<typename Candidates, typename LocationOf>
		requires std::is_invocable_r_v<domain::AnyMonsterLocation, LocationOf, typename Candidates::value_type>
	[[nodiscard]] constexpr auto valid_material_candidates(const PlayerView& view, const Candidates& candidates, LocationOf location_of) noexcept -> bool
	{
		for (auto candidate = candidates.begin(); candidate != candidates.end(); ++candidate)
		{
			const auto& slot = std::invoke(location_of, *candidate);
			const auto location = CardLocation::monster(view.viewer, slot);
			const auto* material = view.card_at(location);
			if (
				!location.monster_slot(view.viewer) ||
				!material ||
				!material->code ||
				material->controller != view.viewer ||
				(material->position != domain::Position::FACE_UP_ATTACK && material->position != domain::Position::FACE_UP_DEFENSE) ||
				std::ranges::find(candidates.begin(), candidate, slot, location_of) != candidate
			)
			{
				return false;
			}
		}

		return true;
	}

	[[nodiscard]] constexpr auto valid_synchro_candidates(const PlayerView& view, const execution::SynchroRequirement& requirement) noexcept -> bool
	{
		const auto valid_candidate = [](const execution::SynchroCandidate& candidate) noexcept -> bool
		{
			return candidate.level != 0;
		};

		return
				requirement.valid_range() &&
				std::ranges::all_of(requirement.candidates, valid_candidate) &&
				valid_material_candidates(view, requirement.candidates, std::mem_fn(&execution::SynchroCandidate::location));
	}

	// 本席可见的一条主动特召路线,同一实例可以对应多条定义
	class SpecialSummonRouteView
	{
	public:
		class NoSelection
		{
		public:
			[[nodiscard]] constexpr auto operator==(const NoSelection&) const noexcept -> bool = default;
		};

		class HandSelection
		{
		public:
			// 脚本要求的选卡张数范围,实际候选不足min时操作端跳过这条路线
			std::size_t min;
			std::size_t max;
			CardLocations candidates;

			[[nodiscard]] constexpr auto operator==(const HandSelection&) const noexcept -> bool = default;
		};

		using requirement_type = std::variant<
			NoSelection,
			HandSelection,
			execution::SynchroRequirement,
			execution::XyzRequirement,
			execution::LinkRequirement
		>;

		CardLocation card;
		dsl::SpecialSummonRoute route;
		// 是否允许选择表侧守备表示
		bool allow_defense;
		// 空表示手续无需选卡,即使min为0,有选卡要求的路线也要提交对应的输入组
		requirement_type requirement;

		[[nodiscard]] constexpr auto operator==(const SpecialSummonRouteView&) const noexcept -> bool = default;
	};

	class SpecialSummonRouteViewList : public std::vector<SpecialSummonRouteView>
	{
	public:
		using vector::vector;
	};

	// 空闲时随PlayerView发给回合玩家,补充操作库构造主动请求所需的本轮事实
	// 两种召唤可以同时可用,消费通召权只影响通常召唤与盖放
	// 组合搜索和未提交的选择由操作库持有,服务端按提交时的真实局面复核
	class ActionContext
	{
	public:
		ActionId id;

		// 仅补充本席怪兽的回合标记与直击能力
		// 目标和表示从PlayerView读取
		class Monster
		{
		public:
			CardLocation card;
			bool summoned;
			bool position_changed;
			bool attacked;
			bool cannot_attack;
			// 仅在战斗阶段计算,表示对方有怪兽时仍可直击,对方空场由操作端从视图判断
			bool direct_attack;

			[[nodiscard]] auto operator==(const Monster&) const noexcept -> bool = default;
		};

		std::vector<Monster> monsters;
		// 本席没有完整脚本与隐藏区域,由权威端给出通过试算的效果引用
		std::vector<action::Activate> activations;
		// 按手牌位置标记魔陷可盖放的区域类型,具体空位由操作端计算
		std::vector<std::optional<domain::Zone>> set_zones;

		// 本回合尚有通常召唤次数,能否进行还取决于阶段和场面
		bool normal_summon_remaining;
		// 主要阶段且有次数时按本席手牌下标排列,无资格的卡对应空列表
		std::vector<execution::NormalSummonRequirementList> normal_summons;
		// 只列出通过来源、条件和次数检查的路线,是否有足够候选与空位由操作端判断
		SpecialSummonRouteViewList special_summons;

		// 检查本席数据与视图的对应关系,动作的合法性由权威会话另行检查
		[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
		{
			for (auto it = monsters.begin(); it != monsters.end(); ++it)
			{
				if (const auto* card = view.card_at(it->card);
					!domain::monster_zones.contains(it->card.zone) ||
					!card ||
					card->controller != view.viewer ||
					std::ranges::find(monsters.begin(), it, it->card, &Monster::card) != it
				)
				{
					return false;
				}
			}

			if (!domain::is_main_phase(view.phase))
			{
				return
						normal_summons.empty() &&
						special_summons.empty() &&
						set_zones.empty() &&
						activations.empty() &&
						(view.phase == domain::Phase::BATTLE || monsters.empty());
			}

			const auto hand = std::ranges::find_if(
				view.zones,
				[&](const PlayerView::Zone& zone) noexcept -> bool
				{
					return zone.player == view.viewer && zone.zone == domain::Zone::HAND;
				}
			);
			if (
				hand == view.zones.end() ||
				hand->count != hand->cards.size() ||
				set_zones.size() != hand->count ||
				normal_summons.size() != (normal_summon_remaining ? hand->count : 0)
			)
			{
				return false;
			}

			for (const auto& activation: activations)
			{
				if (const auto* card = view.card_at(activation.card);
					!card ||
					card->controller != view.viewer ||
					card->code != activation.effect.code
				)
				{
					return false;
				}
			}

			for (auto it = special_summons.begin(); it != special_summons.end(); ++it)
			{
				const auto duplicate = [&](const SpecialSummonRouteView& other) noexcept -> bool
				{
					return other.card == it->card && other.route == it->route;
				};

				const auto code = std::visit(
					[](const auto& ref) noexcept
					{
						return ref.code;
					},
					it->route
				);
				const auto* source = view.card_at(it->card);
				if (
					!source ||
					source->code != code ||
					source->controller != view.viewer ||
					it->card.player != view.viewer ||
					std::ranges::any_of(special_summons.begin(), it, duplicate)
				)
				{
					return false;
				}

				if (
					std::holds_alternative<execution::SynchroRequirement>(it->requirement) ||
					std::holds_alternative<execution::XyzRequirement>(it->requirement) ||
					std::holds_alternative<execution::LinkRequirement>(it->requirement)
				)
				{
					if (
						!it->card.is_extra_deck_card() ||
						source->position != domain::Position::FACE_DOWN_DEFENSE ||
						!std::holds_alternative<dsl::SummonProcedureRef>(it->route)
					)
					{
						return false;
					}

					if (const auto* synchro = std::get_if<execution::SynchroRequirement>(&it->requirement);
						synchro && !valid_synchro_candidates(view, *synchro)
					)
					{
						return false;
					}
					if (const auto* xyz = std::get_if<execution::XyzRequirement>(&it->requirement);
						xyz && (!xyz->valid_range() || !valid_material_candidates(view, xyz->candidates, std::identity{}))
					)
					{
						return false;
					}
					if (const auto* link = std::get_if<execution::LinkRequirement>(&it->requirement);
						link && (it->allow_defense || !link->valid_range() || !valid_material_candidates(view, link->candidates, std::identity{}))
					)
					{
						return false;
					}

					continue;
				}

				if (!it->card.is_hand_card())
				{
					return false;
				}

				if (const auto* selection = std::get_if<SpecialSummonRouteView::HandSelection>(&it->requirement))
				{
					if (selection->min > selection->max)
					{
						return false;
					}

					const auto& cards = selection->candidates;
					for (auto card = cards.begin(); card != cards.end(); ++card)
					{
						if (
							!card->is_hand_card() ||
							card->player != view.viewer ||
							*card->index >= hand->count ||
							!hand->cards[*card->index].code ||
							std::ranges::find(cards.begin(), card, *card) != card
						)
						{
							return false;
						}
					}
				}
			}

			return true;
		}

		[[nodiscard]] constexpr auto operator==(const ActionContext&) const noexcept -> bool = default;
	};
}
