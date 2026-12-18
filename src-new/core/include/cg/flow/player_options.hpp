#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/execution/decision.hpp>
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

	// 仅供当前应答玩家使用,候选下标交给reply_view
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
				using link_type = execution::EventWindow::size_type;
				using amount_type = execution::EventPayload::value_type;

				CardLocation source;
				dsl::EffectRef effect;
				// 只投影当前事件允许公开的信息,不保存关联卡片
				dsl::TriggerSource event;
				link_type chain_link;
				std::optional<domain::Player> player;
				std::optional<amount_type> amount;

				[[nodiscard]] auto operator==(const Choice&) const noexcept -> bool = default;
			};

			bool optional;
			std::vector<Choice> candidates;
		};

		class ChainResponseDecision
		{
		public:
			class Choice
			{
			public:
				CardLocation source;
				// 应答玩家可发动的效果,包括己方盖卡
				dsl::EffectRef effect;
				domain::EffectSpeed speed;
			};

			execution::ChainResponseDecision::size_type length;
			domain::EffectSpeed speed;
			std::vector<Choice> candidates;
		};

		class AttackReplayDecision
		{
		public:
			class Choice : public std::variant<execution::CancelAttack, execution::DirectAttack, CardLocation>
			{
			public:
				using variant::variant;
			};

			CardLocation attacker;
			std::vector<Choice> candidates;
		};

		class CardSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<CardLocation> candidates;
		};

		// 己方牌组检索,卡密可重复,下标仅在当前请求内有效
		class DeckSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<domain::CardCode> candidates;
		};

		class MonsterLocationDecision
		{
		public:
			CardLocation card;
			std::vector<domain::MonsterLocation> candidates;
		};

		class MonsterPositionDecision
		{
		public:
			CardLocation card;
			std::vector<domain::Position> candidates;
		};

		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
					DeckSelectionDecision,
					MonsterLocationDecision,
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
			[[nodiscard]] constexpr auto operator==(const AdvancePhase&) const noexcept -> bool = default;
		};

		// 通常召唤与盖放共用参数,由id.action区分
		class Summon
		{
		public:
			CardLocation card;
			domain::FieldColumn column;
			std::vector<CardLocation> tributes;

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
}
