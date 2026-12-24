#pragma once

#include <array>
#include <string_view>

#include <cg/protocol/player_json.hpp>

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

namespace cg::protocol
{
	class TriggerName
	{
	public:
		dsl::TriggerSource source;
		std::string_view name;
	};

	// 事件和期间使用独立的协议名称,避免阶段和步骤中的同名项产生歧义
	constexpr std::array triggers
	{
			TriggerName{.source = domain::EventCode::NORMAL_SUMMON_DECLARED, .name = "normal_summon_declared"},
			TriggerName{.source = domain::EventCode::NORMAL_SUMMON_NEGATED, .name = "normal_summon_negated"},
			TriggerName{.source = domain::EventCode::NORMAL_SUMMON_SUCCESS, .name = "normal_summon_success"},
			TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_DECLARED, .name = "special_summon_declared"},
			TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_NEGATED, .name = "special_summon_negated"},
			TriggerName{.source = domain::EventCode::SPECIAL_SUMMON_SUCCESS, .name = "special_summon_success"},
			TriggerName{.source = domain::EventCode::FLIP_SUMMON_DECLARED, .name = "flip_summon_declared"},
			TriggerName{.source = domain::EventCode::FLIP_SUMMON_NEGATED, .name = "flip_summon_negated"},
			TriggerName{.source = domain::EventCode::FLIP_SUMMON_SUCCESS, .name = "flip_summon_success"},
			TriggerName{.source = domain::EventCode::FLIP, .name = "flip"},
			TriggerName{.source = domain::EventCode::ATTACK_DECLARED, .name = "attack_declared"},
			TriggerName{.source = domain::EventCode::BATTLE_DESTROYED, .name = "battle_destroyed"},
			TriggerName{.source = domain::EventCode::BATTLE_DAMAGE, .name = "battle_damage"},
			TriggerName{.source = domain::EventCode::DESTROYED, .name = "destroyed"},
			TriggerName{.source = domain::EventCode::EFFECT_DESTROYED, .name = "effect_destroyed"},
			TriggerName{.source = domain::EventCode::SENT_TO_GRAVEYARD, .name = "sent_to_graveyard"},
			TriggerName{.source = domain::EventCode::BANISHED, .name = "banished"},
			TriggerName{.source = domain::EventCode::RETURNED_TO_HAND, .name = "returned_to_hand"},
			TriggerName{.source = domain::EventCode::RETURNED_TO_DECK, .name = "returned_to_deck"},
			TriggerName{.source = domain::EventCode::SENT_TO_EXTRA_DECK, .name = "sent_to_extra_deck"},
			TriggerName{.source = domain::EventCode::LEFT_FIELD, .name = "left_field"},
			TriggerName{.source = domain::EventCode::EQUIPPED, .name = "equipped"},
			TriggerName{.source = domain::EventCode::CARD_DRAWN, .name = "card_drawn"},
			TriggerName{.source = domain::EventCode::MONSTER_SET, .name = "monster_set"},
			TriggerName{.source = domain::EventCode::SPELL_TRAP_SET, .name = "spell_trap_set"},
			TriggerName{.source = domain::EventCode::POSITION_CHANGED, .name = "position_changed"},
			TriggerName{.source = domain::EventCode::RELEASED, .name = "released"},
			TriggerName{.source = domain::EventCode::DISCARDED, .name = "discarded"},
			TriggerName{.source = domain::EventCode::EFFECT_DAMAGE, .name = "effect_damage"},
			TriggerName{.source = domain::EventCode::RECOVERED, .name = "recovered"},
			TriggerName{.source = domain::EventCode::CHAINING, .name = "chaining"},
			TriggerName{.source = domain::EventCode::CHAIN_SOLVED, .name = "chain_solved"},
			TriggerName{.source = domain::EventCode::PHASE_STARTED, .name = "phase_started"},

			TriggerName{.source = dsl::PeriodRef{domain::Phase::DRAW}, .name = "phase_draw"},
			TriggerName{.source = dsl::PeriodRef{domain::Phase::STANDBY}, .name = "phase_standby"},
			TriggerName{.source = dsl::PeriodRef{domain::Phase::MAIN_1}, .name = "phase_main_1"},
			TriggerName{.source = dsl::PeriodRef{domain::Phase::BATTLE}, .name = "phase_battle"},
			TriggerName{.source = dsl::PeriodRef{domain::Phase::MAIN_2}, .name = "phase_main_2"},
			TriggerName{.source = dsl::PeriodRef{domain::Phase::END}, .name = "phase_end"},

			TriggerName{.source = dsl::PeriodRef{domain::BattleStep::START}, .name = "battle_step_start"},
			TriggerName{.source = dsl::PeriodRef{domain::BattleStep::BATTLE}, .name = "battle_step_battle"},
			TriggerName{.source = dsl::PeriodRef{domain::BattleStep::DAMAGE}, .name = "battle_step_damage"},
			TriggerName{.source = dsl::PeriodRef{domain::BattleStep::END}, .name = "battle_step_end"},
			TriggerName{.source = dsl::PeriodRef{domain::DamageStep::START}, .name = "damage_step_start"},
			TriggerName{.source = dsl::PeriodRef{domain::DamageStep::BEFORE_CALCULATION}, .name = "damage_step_before_calculation"},
			TriggerName{.source = dsl::PeriodRef{domain::DamageStep::PERFORM_CALCULATION}, .name = "damage_step_perform_calculation"},
			TriggerName{.source = dsl::PeriodRef{domain::DamageStep::AFTER_CALCULATION}, .name = "damage_step_after_calculation"},
			TriggerName{.source = dsl::PeriodRef{domain::DamageStep::END}, .name = "damage_step_end"},
	};

	static_assert(
		triggers.size() ==
		magic_enum::enum_count<domain::EventCode>() +
		magic_enum::enum_count<domain::Phase>() +
		magic_enum::enum_count<domain::BattleStep>() +
		magic_enum::enum_count<domain::DamageStep>()
	);

	[[nodiscard]] auto name(domain::WinReason reason) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Player player) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Zone zone) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::Phase phase) noexcept -> std::string_view;
	[[nodiscard]] auto name(domain::LinkMarker marker) noexcept -> std::string_view;
	[[nodiscard]] auto markers(utility::EnumMask<domain::LinkMarker> arrows) noexcept -> nlohmann::json;
}

namespace cg::flow
{
	auto to_json(nlohmann::json& result, const PlayerView::Card& card) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerView::Zone& zone) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerView::FieldSlot& slot) noexcept -> void;

	auto to_json(nlohmann::json& result, const ActionContext& context) noexcept -> void;
	auto to_json(nlohmann::json& result, const ActionId& id) noexcept -> void;
	auto to_json(nlohmann::json& result, const DecisionId& id) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::SelectionCard& selection) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::TriggerOrderDecision::Choice& choice) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::ChainResponseDecision::Choice& choice) noexcept -> void;
	auto to_json(nlohmann::json& result, const PlayerDecisionView::AttackReplayDecision::choice_type& choice) noexcept -> void;

	auto from_json(const nlohmann::json& value, ActionId& id) noexcept(false) -> void;
	auto from_json(const nlohmann::json& value, DecisionId& id) noexcept(false) -> void;
}
