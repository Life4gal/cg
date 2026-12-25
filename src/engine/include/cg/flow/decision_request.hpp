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
				handles_type cards;
				std::optional<domain::Player> player;
				std::optional<execution::EventPayload::value_type> amount;
			};

			using candidates_type = std::vector<Choice>;

			candidates_type candidates;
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

			using candidates_type = std::vector<Choice>;

			execution::ChainResponseDecision::size_type length;
			domain::EffectSpeed speed;
			candidates_type candidates;
		};

		// execution::AttackReplayDecision
		class AttackReplayDecision
		{
		public:
			// execution::AttackReplayChoice
			using choice_type = execution::AttackChoice<Handle>;

			using candidates_type = std::vector<choice_type>;

			Handle attacker;
			candidates_type candidates;
		};

		// execution::CardSelectionDecision
		class CardSelectionDecision
		{
		public:
			using candidates_type = handles_type;
			using size_type = candidates_type::size_type;

			size_type min;
			size_type max;
			candidates_type candidates;
		};

		// execution::OverlaySelectionDecision
		class OverlaySelectionDecision
		{
		public:
			Handle host;
			handles_type candidates;
		};

		// execution::MonsterLocationDecision
		class MonsterLocationDecision
		{
		public:
			using candidates_type = std::vector<domain::AnyMonsterLocation>;

			Handle card;
			candidates_type candidates;
		};

		// execution::SpellTrapLocationDecision
		class SpellTrapLocationDecision
		{
		public:
			using candidates_type = std::vector<domain::SpellTrapLocation>;

			Handle card;
			candidates_type candidates;
		};

		// execution::MonsterPositionDecision
		class MonsterPositionDecision
		{
		public:
			using candidates_type = std::vector<domain::Position>;

			Handle card;
			candidates_type candidates;
		};

		// execution::SynchroMaterialDecision
		class SynchroMaterialDecision
		{
		public:
			Handle card;
			execution::SynchroSelection selection;
		};

		class LinkMaterialDecision
		{
		public:
			Handle card;
			execution::LinkSelection selection;
		};

		// execution::XyzProcedureDecision
		class XyzProcedureDecision
		{
		public:
			using candidates_type = std::vector<execution::XyzProcedureChoice>;

			Handle card;
			candidates_type candidates;
		};

		// execution::XyzMaterialDecision
		class XyzMaterialDecision
		{
		public:
			Handle card;
			dsl::SummonProcedureRef route;
			execution::XyzSelection selection;
		};

		// execution::Decision
		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
					OverlaySelectionDecision,
					MonsterLocationDecision,
					SpellTrapLocationDecision,
					MonsterPositionDecision,
					SynchroMaterialDecision,
					LinkMaterialDecision,
					XyzProcedureDecision,
					XyzMaterialDecision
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
