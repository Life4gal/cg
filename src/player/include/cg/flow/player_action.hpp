#pragma once

#include <cg/flow/card_location.hpp>
#include <cg/domain/phase.hpp>
#include <cg/dsl/special_summon_route.hpp>
#include <cg/execution/normal_summon_requirement.hpp>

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
			CardLocation card;
			// 对应卡片定义中的效果外手续或未分类效果
			dsl::SpecialSummonRoute route;
			// 按手续声明顺序每项输入一组卡,当前支持无输入或一组己方手牌
			std::vector<CardLocations> inputs;
			// 相对召唤玩家而言,怪兽要出场到哪一方的场上
			domain::RelativePlayer player;
			// 出场区域、列和表示形式,当前支持己方主怪兽区的表侧攻击或表侧守备
			domain::AnyMonsterPlacement placement;

			[[nodiscard]] constexpr auto valid_locations() const noexcept -> bool
			{
				const auto* destination = std::get_if<domain::MonsterPlacement>(&placement);
				if (
					inputs.size() > 1 ||
					!card.is_hand_card() ||
					player != domain::RelativePlayer::SELF ||
					!destination ||
					!std::ranges::contains(domain::field_columns, destination->column) ||
					(destination->position != domain::Position::FACE_UP_ATTACK && destination->position != domain::Position::FACE_UP_DEFENSE)
				)
				{
					return false;
				}

				for (const auto& group: inputs)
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
