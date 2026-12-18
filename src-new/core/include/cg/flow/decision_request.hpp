#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/execution/decision.hpp>
#include <cg/flow/input_id.hpp>
#include <cg/flow/handle.hpp>

namespace cg::flow
{
	// 权威端自有数据
	// Handle是局内实例标识,发送给玩家前仍需转换视角
	class DecisionRequest
	{
	public:
		// execution::TriggerOrderDecision
		class TriggerOrderDecision
		{
		public:
			// execution::TriggerChoice
			class Choice
			{
			public:
				// execution::EffectSource
				Handle source;
				dsl::EffectRef::index_type index;
				// execution::EventWindow
				dsl::TriggerSource event;
				execution::EventWindow::size_type chain_link;
				// execution::EventWindow.EventPayload
				std::vector<Handle> cards;
				std::optional<domain::Player> player;
				std::optional<execution::EventPayload::value_type> amount;
			};

			std::vector<Choice> candidates;
			bool optional;
		};

		// execution::ChainResponseDecision
		class ChainResponseDecision
		{
		public:
			// execution::ChainResponseChoice
			class Choice
			{
			public:
				Handle source;
				dsl::EffectRef effect;
				domain::EffectSpeed speed;
			};

			execution::ChainResponseDecision::size_type length;
			domain::EffectSpeed speed;
			std::vector<Choice> candidates;
		};

		// execution::AttackReplayDecision
		class AttackReplayDecision
		{
		public:
			// execution::AttackReplayChoice
			class Choice : public std::variant<execution::CancelAttack, execution::DirectAttack, Handle>
			{
			public:
				using variant::variant;
			};

			Handle attacker;
			std::vector<Choice> candidates;
		};

		// execution::CardSelectionDecision
		class CardSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<Handle> candidates;
		};

		// execution::MonsterLocationDecision
		class MonsterLocationDecision
		{
		public:
			Handle card;
			std::vector<domain::MonsterLocation> candidates;
		};

		// execution::MonsterPositionDecision
		class MonsterPositionDecision
		{
		public:
			Handle card;
			std::vector<domain::Position> candidates;
		};

		// execution::Decision
		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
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
}
