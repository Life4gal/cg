#pragma once

#include <algorithm>
#include <optional>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/dsl/effect_ref.hpp>
#include <cg/dsl/trigger_source.hpp>

#include <cg/execution/attack_choice.hpp>
#include <cg/execution/normal_summon_requirement.hpp>

#include <cg/flow/input_id.hpp>

namespace cg::flow
{
	// 对应同一等待点的PlayerView,身份按该视图读取
	class CardLocation
	{
	public:
		// 共享额外怪兽区为空
		std::optional<domain::Player> player;
		// 区域
		domain::Zone zone;
		// 场上格位使用列,场地魔法区为空
		std::optional<domain::FieldColumn> column;
		// 己方手牌或墓地使用PlayerView::Zone::cards的下标
		std::optional<std::size_t> index;

		[[nodiscard]] constexpr auto operator==(const CardLocation&) const noexcept -> bool = default;
	};

	// 仅供当前应答玩家使用,候选下标交给PlayerSession::reply
	class PlayerDecisionView
	{
	public:
		// 同一优先级内按答复顺序入链,选发组允许只选部分或全部放过
		class TriggerOrderDecision
		{
		public:
			class Choice
			{
			public:
				// execution::EventWindow::size_type
				using link_type = std::uint16_t;
				// execution::EventPayload::value_type
				using amount_type = std::underlying_type_t<domain::AttackDefense>;

				CardLocation source;
				dsl::EffectRef effect;
				// 只投影当前事件允许公开的信息,不保存关联卡片
				dsl::TriggerSource event;
				link_type chain_link;
				std::optional<domain::Player> player;
				std::optional<amount_type> amount;

				[[nodiscard]] auto operator==(const Choice&) const noexcept -> bool = default;
			};

			using candidates_type = std::vector<Choice>;

			bool optional;
			candidates_type candidates;
		};

		class ChainResponseDecision
		{
		public:
			// execution::ChainResponseDecision::size_type
			using length_type = std::uint16_t;

			class Choice
			{
			public:
				CardLocation source;
				// 应答玩家可发动的效果,包括己方盖卡
				dsl::EffectRef effect;
				domain::EffectSpeed speed;
			};

			using candidates_type = std::vector<Choice>;

			std::uint16_t length;
			domain::EffectSpeed speed;
			bool has_hint;
			candidates_type candidates;
		};

		class AttackReplayDecision
		{
		public:
			class Choice : public std::variant<execution::CancelAttack, execution::DirectAttack, CardLocation>
			{
			public:
				using variant::variant;
			};

			using candidates_type = std::vector<Choice>;

			CardLocation attacker;
			candidates_type candidates;
		};

		// 牌组卡只显示卡密,同名实例按本题下标区分
		class DeckCard
		{
		public:
			domain::CardCode code;

			[[nodiscard]] constexpr auto operator==(const DeckCard&) const noexcept -> bool = default;
		};

		class SelectionCard : public std::variant<CardLocation, DeckCard>
		{
		public:
			using variant::variant;
		};

		class CardSelectionDecision
		{
		public:
			using candidates_type = std::vector<SelectionCard>;
			using size_type = candidates_type::size_type;

			size_type min;
			size_type max;
			candidates_type candidates;
		};

		class FieldLocationDecision
		{
		public:
			using candidates_type = std::vector<CardLocation>;

			SelectionCard card;
			candidates_type candidates;
		};

		class MonsterPositionDecision
		{
		public:
			using candidates_type = std::vector<domain::Position>;

			SelectionCard card;
			candidates_type candidates;
		};

		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
					FieldLocationDecision,
					MonsterPositionDecision
				>
		{
		public:
			using variant::variant;
		};

		DecisionId id;

		domain::Player player;
		Payload payload;
	};

	class PlayerActionView
	{
	public:
		class AdvancePhase
		{
		public:
			// 空表示结束回合
			std::optional<domain::Phase> destination;

			[[nodiscard]] constexpr auto operator==(const AdvancePhase&) const noexcept -> bool = default;
		};

		// 通常召唤与盖放共用参数,由id.action区分
		class Summon
		{
		public:
			CardLocation card;
			domain::FieldColumn column;
			std::vector<CardLocation> tributes;

			// 仅检查位置的表示,具体席位、占位和祭品组合由权威会话核对
			[[nodiscard]] constexpr auto valid_locations() const noexcept -> bool
			{
				const auto valid_player = [](const std::optional<domain::Player> player) noexcept -> bool
				{
					return player == domain::Player::FIRST || player == domain::Player::SECOND;
				};

				if (card.zone != domain::Zone::HAND || !valid_player(card.player) || card.column || !card.index ||
				    !std::in_range<domain::HandLocation::size_type>(*card.index) || !std::ranges::contains(domain::field_columns, column) ||
				    tributes.size() > execution::NormalSummonTribute::max_count)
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
							valid_player(tribute.player) &&
							std::ranges::contains(domain::field_columns, *tribute.column);
					const auto extra =
							tribute.zone == domain::Zone::EXTRA_MONSTER &&
							!tribute.player &&
							std::ranges::contains(domain::extra_columns, *tribute.column);
					if (!main && !extra)
					{
						return false;
					}
				}

				return true;
			}

			[[nodiscard]] constexpr auto operator==(const Summon&) const noexcept -> bool = default;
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

		class Candidate : public std::variant<
					AdvancePhase,
					Summon,
					FlipSummon,
					ChangePosition,
					DeclareAttack,
					Activate,
					SetSpellTrap
				>
		{
		public:
			using variant::variant;
		};

		CatalogId id;

		domain::Player player;
		std::vector<Candidate> candidates;

		[[nodiscard]] constexpr auto operator==(const PlayerActionView&) const noexcept -> bool = default;
	};

	// 逐类迁移主动操作,完整参数与目录下标互斥
	class PlayerActionInput : public std::variant<std::size_t, PlayerActionView::Summon>
	{
	public:
		using variant::variant;
	};
}
