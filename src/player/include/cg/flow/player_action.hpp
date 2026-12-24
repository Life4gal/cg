#pragma once

#include <cg/domain/phase.hpp>

#include <cg/dsl/special_summon_route.hpp>

#include <cg/execution/summon/special_summon_parameters.hpp>
#include <cg/execution/summon/normal_summon_requirement.hpp>

#include <cg/flow/card_location.hpp>

namespace cg::flow
{
	namespace action
	{
		class AdvancePhase
		{
		public:
			// 空表示结束回合
			std::optional<domain::Phase> destination;

			[[nodiscard]] constexpr auto operator==(const AdvancePhase&) const noexcept -> bool = default;
		};

		// 通常召唤和盖放共用祭品与落点约束
		class NormalSummon
		{
		public:
			CardLocation card;
			domain::FieldColumn column;
			// 提交本次要解放的全部怪兽,服务端按实际控制者、区域和列排序后记录
			CardLocations tributes;
			domain::NormalSummonType type;

			// 仅检查位置的表示,具体席位、占位和祭品组合由权威会话核对
			[[nodiscard]] constexpr auto valid_locations() const noexcept -> bool
			{
				if (
					(type != domain::NormalSummonType::SUMMON && type != domain::NormalSummonType::SET) ||
					!card.is_hand_card() ||
					!std::ranges::contains(domain::field_columns, column) ||
					tributes.size() > execution::NormalSummonTribute::max_count
				)
				{
					return false;
				}

				for (const auto& tribute: tributes)
				{
					if (tribute.index || !tribute.column)
					{
						return false;
					}

					const auto main =
							tribute.zone == domain::Zone::MONSTER &&
							(tribute.player == domain::Player::FIRST || tribute.player == domain::Player::SECOND) &&
							std::ranges::contains(domain::field_columns, *tribute.column);
					const auto extra =
							tribute.zone == domain::Zone::EXTRA_MONSTER &&
							!tribute.player.has_value() &&
							std::ranges::contains(domain::extra_columns, *tribute.column);
					if (!main && !extra)
					{
						return false;
					}
				}

				return true;
			}

			[[nodiscard]] constexpr auto operator==(const NormalSummon&) const noexcept -> bool = default;
		};

		// 玩家确认的单只主动特召手续,来源和输入均使用提交前的本席位置
		class SpecialSummon
		{
		public:
			using parameters_type = execution::SpecialSummonParameters<CardLocations>;

			using inputs_type = parameters_type::inputs_type;
			using synchro_materials_type = parameters_type::synchro_materials_type;
			using xyz_materials_type = parameters_type::xyz_materials_type;
			using link_materials_type = parameters_type::link_materials_type;

			CardLocation card;
			// 对应卡片定义中的效果外手续或未分类效果
			dsl::SpecialSummonRoute route;
			// 手牌手续输入、同调、超量与连接素材不能混用
			parameters_type parameters;
			// 相对召唤玩家而言,怪兽要出场到哪一方的场上
			domain::RelativePlayer player;
			// 出场区域、列和表示形式,额外区与主区即使同列也不能互换
			domain::AnyMonsterPlacement placement;

			[[nodiscard]] constexpr auto valid_locations() const noexcept -> bool
			{
				if (const auto position = domain::position_of(placement);
					player != domain::RelativePlayer::SELF ||
					(position != domain::Position::FACE_UP_ATTACK && position != domain::Position::FACE_UP_DEFENSE)
				)
				{
					return false;
				}

				const auto slot = domain::direct_location_of(placement);
				const auto* main = std::get_if<domain::MonsterLocation>(&slot);
				if (
					main
						? //
						!std::ranges::contains(domain::field_columns, main->column)
						: //
						!std::ranges::contains(domain::extra_columns, std::get<domain::ExtraMonsterLocation>(slot).column)
				)
				{
					return false;
				}

				const auto valid_direct_materials = [&](const auto& cards) noexcept -> bool
				{
					if (
						!card.is_extra_deck_card() ||
						!std::holds_alternative<dsl::SummonProcedureRef>(route) ||
						cards.empty() ||
						cards.size() > domain::total_field_columns + domain::total_extra_columns
					)
					{
						return false;
					}

					for (auto it = cards.begin(); it != cards.end(); ++it)
					{
						if (
							!it->monster_slot(*card.player) ||
							std::ranges::find(cards.begin(), it, *it) != it
						)
						{
							return false;
						}
					}

					return true;
				};

				if (const auto* link = std::get_if<link_materials_type>(&parameters))
				{
					return
							domain::position_of(placement) == domain::Position::FACE_UP_ATTACK &&
							valid_direct_materials(link->cards);
				}
				if (const auto* xyz = std::get_if<xyz_materials_type>(&parameters))
				{
					return valid_direct_materials(xyz->cards);
				}
				if (const auto* materials = std::get_if<synchro_materials_type>(&parameters))
				{
					if (
						!card.is_extra_deck_card() ||
						!std::holds_alternative<dsl::SummonProcedureRef>(route) ||
						!materials->tuner.monster_slot(*card.player) ||
						materials->non_tuners.empty() ||
						materials->non_tuners.size() >= domain::total_field_columns + domain::total_extra_columns
					)
					{
						return false;
					}

					const auto& others = materials->non_tuners;
					for (auto it = others.begin(); it != others.end(); ++it)
					{
						if (
							!it->monster_slot(*card.player) ||
							*it == materials->tuner ||
							std::ranges::find(others.begin(), it, *it) != it
						)
						{
							return false;
						}
					}

					return true;
				}
				if (const auto* inputs = std::get_if<inputs_type>(&parameters))
				{
					const auto& groups = inputs->groups;
					if (groups.size() > 1 || !card.is_hand_card() || !main)
					{
						return false;
					}

					for (const auto& group: groups)
					{
						for (auto it = group.begin(); it != group.end(); ++it)
						{
							if (
								!it->is_hand_card() ||
								it->player != card.player ||
								std::ranges::find(group.begin(), it, *it) != it
							)
							{
								return false;
							}
						}
					}

					return true;
				}

				std::unreachable();
			}

			[[nodiscard]] constexpr auto operator==(const SpecialSummon&) const noexcept -> bool = default;
		};

		class FlipSummon
		{
		public:
			CardLocation card;

			[[nodiscard]] constexpr auto operator==(const FlipSummon&) const noexcept -> bool = default;
		};

		class ChangePosition
		{
		public:
			CardLocation card;
			domain::Position position;

			[[nodiscard]] constexpr auto operator==(const ChangePosition&) const noexcept -> bool = default;
		};

		class DeclareAttack
		{
		public:
			CardLocation attacker;
			// 空表示直接攻击
			std::optional<CardLocation> target;

			[[nodiscard]] constexpr auto operator==(const DeclareAttack&) const noexcept -> bool = default;
		};

		// 主动开链只指定来源实例与效果定义,发动时的选列、支付和取对象由权威流程另行处理
		class Activate
		{
		public:
			CardLocation card;
			dsl::EffectRef effect;

			[[nodiscard]] constexpr auto operator==(const Activate&) const noexcept -> bool = default;
		};

		class SetSpellTrap
		{
		public:
			CardLocation card;
			domain::Placement placement;

			[[nodiscard]] constexpr auto operator==(const SetSpellTrap&) const noexcept -> bool = default;
		};
	}

	// 局面中的位置按同一ActionId对应的PlayerView解释
	// 仅正式待答允许用候选下标作答
	class PlayerAction : public std::variant<
				action::AdvancePhase,
				action::NormalSummon,
				action::SpecialSummon,
				action::FlipSummon,
				action::ChangePosition,
				action::DeclareAttack,
				action::Activate,
				action::SetSpellTrap
			>
	{
	public:
		using variant::variant;
	};
}
