#pragma once

#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/dsl/effect_ref.hpp>
#include <cg/dsl/trigger_source.hpp>

#include <cg/execution/attack_choice.hpp>
#include <cg/execution/summon/synchro.hpp>
#include <cg/execution/summon/xyz.hpp>

#include <cg/flow/input_id.hpp>
#include <cg/flow/action_context.hpp>
#include <cg/flow/card_location.hpp>

namespace cg::flow
{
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

				[[nodiscard]] auto operator==(const Choice&) const noexcept -> bool = default;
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
			using choice_type = execution::AttackChoice<CardLocation>;

			using candidates_type = std::vector<choice_type>;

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

		// 候选固定为宿主当前公开的完整素材序列,按原序号选一张
		class OverlaySelectionDecision
		{
		public:
			CardLocation host;

			[[nodiscard]] constexpr auto candidates_for(const PlayerView& view) const noexcept -> std::span<const PlayerView::Overlay>
			{
				if (
					host.index.has_value() ||
					!host.column.has_value() ||
					!domain::monster_zones.contains(host.zone)
				)
				{
					return {};
				}

				for (const auto& slot: view.field)
				{
					if (
						slot.zone == host.zone &&
						slot.player == host.player &&
						slot.column == host.column &&
						slot.card.has_value() &&
						slot.card->controller == view.viewer
					)
					{
						return slot.overlays;
					}
				}

				return {};
			}

			[[nodiscard]] constexpr auto valid_for(const PlayerView& view) const noexcept -> bool
			{
				return !candidates_for(view).empty();
			}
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

		class SynchroMaterialDecision
		{
		public:
			CardLocation card;
			execution::SynchroSelection selection;

			[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
			{
				if (const auto* source = view.card_at(card);
					!card.is_extra_deck_card() ||
					card.player != view.viewer ||
					!source ||
					!source->code.has_value() ||
					source->controller != view.viewer ||
					source->position != domain::Position::FACE_DOWN_DEFENSE ||
					!view.valid_synchro_candidates(selection.requirement)
				)
				{
					return false;
				}

				return selection.field == view.make_extra_summon_field() && selection.can_finish({});
			}
		};

		class LinkMaterialDecision
		{
		public:
			CardLocation card;
			execution::LinkSelection selection;

			[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
			{
				const auto* source = view.card_at(card);

				return
						card.is_extra_deck_card() &&
						card.player == view.viewer &&
						source &&
						source->code.has_value() &&
						source->controller == view.viewer &&
						source->position == domain::Position::FACE_DOWN_DEFENSE &&
						view.valid_material_candidates(selection.requirement.candidates, std::identity{}) &&
						selection.field == view.make_link_field() &&
						selection.can_finish({});
			}
		};

	private:
		[[nodiscard]] static auto valid_xyz(const PlayerView& view, const CardLocation& card, const execution::XyzRequirement& requirement) noexcept -> bool
		{
			const auto* source = view.card_at(card);

			return
					card.is_extra_deck_card() &&
					card.player == view.viewer &&
					source &&
					source->code.has_value() &&
					source->controller == view.viewer &&
					source->position == domain::Position::FACE_DOWN_DEFENSE &&
					view.valid_material_candidates(requirement.candidates, std::identity{}) &&
					requirement.can_complete({});
		}

	public:
		class XyzProcedureDecision
		{
		public:
			CardLocation card;
			std::vector<execution::XyzRequirement> candidates;

			[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
			{
				return
						candidates.size() > 1 &&
						std::ranges::all_of(
							candidates,
							[&](const execution::XyzRequirement& requirement) noexcept -> bool
							{
								return valid_xyz(view, card, requirement);
							}
						);
			}
		};

		class XyzMaterialDecision
		{
		public:
			CardLocation card;
			execution::XyzSelection selection;

			[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
			{
				return valid_xyz(view, card, selection.requirement);
			}
		};

		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					OverlaySelectionDecision,
					CardSelectionDecision,
					FieldLocationDecision,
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

		[[nodiscard]] auto valid_for(const PlayerView& view) const noexcept -> bool
		{
			return std::visit(
				[&](const auto& question) noexcept
				{
					if constexpr (requires { question.valid_for(view); })
					{
						return question.valid_for(view);
					}

					return true;
				},
				payload
			);
		}
	};
}
