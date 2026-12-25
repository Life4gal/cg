#pragma once

#include <optional>
#include <random>

#include <cg/utility/inline_vector.hpp>

#include <cg/dsl/vocabulary.hpp>

#include <cg/execution/value.hpp>
#include <cg/execution/task.hpp>
#include <cg/execution/decision_driver.hpp>
#include <cg/execution/resolution.hpp>
#include <cg/execution/disclosure.hpp>

namespace cg
{
	namespace dsl
	{
		class Expression;
		class ExpressionList;
	}

	namespace state
	{
		class State;
	}

	namespace content
	{
		class CardSet;
	}

	namespace execution
	{
		enum class InvokeMode : std::uint8_t;
		class Binding;
		class Context;
		class CardStateResolver;
		class Interpreter;
	}
}

namespace cg::execution::primitives
{
	// 只在本次分派期间借用对局资源
	// 作用域参数保留原表达式,其余参数按原位置读取
	class Call
	{
	public:
		// 原语实参(位置参数)
		// - 小容量内联,避免每次原语调用一次堆分配
		using argument_list_type = utility::InlineVector<std::optional<Value>, 6>;

		// 借用本局的状态、随机源和选择器
		std::reference_wrapper<state::State> state;
		std::reference_wrapper<std::mt19937_64> random;
		std::reference_wrapper<const DecisionDriver> decisions;

		std::reference_wrapper<DisclosureList> disclosures;

		// 同一局的脚本集合、属性解析器和解释器
		std::reference_wrapper<const content::CardSet> card_set;
		std::reference_wrapper<const CardStateResolver> card_state_resolver;
		std::reference_wrapper<const Interpreter> interpreter;

		dsl::Primitive primitive;
		std::reference_wrapper<const dsl::ExpressionList> expressions;
		argument_list_type arguments;

		template<typename T>
		[[nodiscard]] constexpr auto argument(const std::size_t index) const noexcept -> const T*
		{
			if (index >= arguments.size() || !arguments[index].has_value())
			{
				return nullptr;
			}

			return std::get_if<T>(&*arguments[index]);
		}
	};

	using handler_type = auto(const Call&, Context&) noexcept -> std::optional<Value>;
	using action_handler_type = auto(const Call&, Context&, StatementResult&) noexcept -> std::optional<Value>;
	using interactive_handler_type = auto(const Call&, Context&) noexcept -> Task<std::optional<Value>>;

	[[nodiscard]] auto find_handler(dsl::Primitive primitive) noexcept -> handler_type*;
	[[nodiscard]] auto find_action_handler(dsl::Primitive primitive) noexcept -> action_handler_type*;
	[[nodiscard]] auto find_interactive_handler(dsl::Primitive primitive) noexcept -> interactive_handler_type*;

	// ---------------- PREDICATE ----------------

	[[nodiscard]] handler_type can_change_to_face_down;
	[[nodiscard]] handler_type can_link_summon;
	[[nodiscard]] handler_type can_normal_summon;
	[[nodiscard]] handler_type can_synchro_summon;
	[[nodiscard]] handler_type can_xyz_summon;
	[[nodiscard]] handler_type has_defense;
	[[nodiscard]] handler_type has_free_main_monster_zone;
	[[nodiscard]] handler_type has_level;
	[[nodiscard]] handler_type has_player_state;
	[[nodiscard]] handler_type has_state;
	[[nodiscard]] handler_type is_archetype;
	[[nodiscard]] handler_type is_attribute;
	[[nodiscard]] handler_type is_card_subtype;
	[[nodiscard]] handler_type is_card_type;
	[[nodiscard]] handler_type is_code;
	[[nodiscard]] handler_type is_face_up;
	[[nodiscard]] handler_type is_in_zone;
	[[nodiscard]] handler_type is_level;
	[[nodiscard]] handler_type is_printed_unknown;
	[[nodiscard]] handler_type is_race;
	[[nodiscard]] handler_type meets_revive_limit;
	[[nodiscard]] handler_type origin_has_defense;
	[[nodiscard]] handler_type origin_has_level;
	[[nodiscard]] handler_type origin_is_archetype;
	[[nodiscard]] handler_type origin_is_attribute;
	[[nodiscard]] handler_type origin_is_card_subtype;
	[[nodiscard]] handler_type origin_is_card_type;
	[[nodiscard]] handler_type origin_is_level;
	[[nodiscard]] handler_type origin_is_race;
	[[nodiscard]] handler_type sent_to_graveyard_this_turn;
	[[nodiscard]] handler_type state_card;
	[[nodiscard]] handler_type summoned_from_hand;

	// ---------------- QUERY ----------------

	[[nodiscard]] handler_type attack;
	[[nodiscard]] handler_type candidate_card;
	[[nodiscard]] handler_type chain_activation_is_negatable;
	[[nodiscard]] handler_type chain_exists;
	[[nodiscard]] handler_type chain_is_card_activation;
	[[nodiscard]] handler_type defense;
	[[nodiscard]] handler_type equipped_card;
	[[nodiscard]] handler_type event_amount;
	[[nodiscard]] handler_type event_card;
	[[nodiscard]] handler_type event_cards;
	[[nodiscard]] handler_type event_player;
	[[nodiscard]] handler_type exists_matching;
	[[nodiscard]] handler_type find_cards;
	[[nodiscard]] handler_type group_size;
	[[nodiscard]] handler_type level;
	[[nodiscard]] handler_type origin_attack;
	[[nodiscard]] handler_type origin_defense;
	[[nodiscard]] handler_type origin_level;
	[[nodiscard]] handler_type overlay_count;
	[[nodiscard]] handler_type player_state;
	[[nodiscard]] handler_type printed_attack;
	[[nodiscard]] handler_type printed_defense;
	[[nodiscard]] handler_type printed_level;
	[[nodiscard]] handler_type printed_rank;
	[[nodiscard]] handler_type sole_card;
	[[nodiscard]] handler_type card_state;
	[[nodiscard]] handler_type summon_material_count;
	[[nodiscard]] handler_type this_card;

	// ---------------- SELECT ----------------

	[[nodiscard]] interactive_handler_type pick_cost;
	[[nodiscard]] interactive_handler_type pick_resolution;
	[[nodiscard]] interactive_handler_type pick_target;

	// ---------------- ACTION ----------------

	[[nodiscard]] handler_type add_to_hand;
	[[nodiscard]] handler_type banish;
	[[nodiscard]] handler_type cannot_activate_effects;
	[[nodiscard]] handler_type change_attack_target;
	[[nodiscard]] handler_type change_position;
	[[nodiscard]] handler_type destroy;
	[[nodiscard]] interactive_handler_type detach_overlay;
	[[nodiscard]] handler_type discard;
	[[nodiscard]] action_handler_type draw;
	[[nodiscard]] action_handler_type effect_damage;
	[[nodiscard]] handler_type grant_base_numeric_property;
	[[nodiscard]] handler_type grant_normal_summon;
	[[nodiscard]] handler_type grant_numeric_property;
	[[nodiscard]] handler_type link_summon_after_resolution;
	[[nodiscard]] handler_type negate_activation;
	[[nodiscard]] handler_type negate_activation_and_destroy;
	[[nodiscard]] handler_type negate_attack;
	[[nodiscard]] handler_type negate_effect;
	[[nodiscard]] handler_type negate_effect_and_destroy;
	[[nodiscard]] handler_type negate_effects;
	[[nodiscard]] handler_type negate_summon;
	[[nodiscard]] handler_type pay_half_life;
	[[nodiscard]] handler_type pay_life;
	[[nodiscard]] handler_type prevent_attack_this_turn;
	[[nodiscard]] handler_type recover_life;
	[[nodiscard]] handler_type release;
	[[nodiscard]] handler_type return_to_deck;
	[[nodiscard]] handler_type reveal;
	[[nodiscard]] interactive_handler_type ritual_summon;
	[[nodiscard]] handler_type send_to_graveyard;
	[[nodiscard]] handler_type set_player_state;
	[[nodiscard]] handler_type set_state;
	[[nodiscard]] handler_type set_state_card;
	[[nodiscard]] handler_type shuffle_deck;
	[[nodiscard]] interactive_handler_type special_summon;
	[[nodiscard]] handler_type synchro_summon_after_resolution;
	[[nodiscard]] handler_type xyz_summon_after_resolution;

	// ---------------- SELECT ----------------

	[[nodiscard]] auto selection_options(const Call& call, Context& context) noexcept -> std::optional<CardSelectionOptions>;
	// 复核已选实例,只对本次提交的组求值筛选条件
	[[nodiscard]] auto accepts_selection(const Call& call, Context& context, const Group& selected) noexcept -> bool;
	[[nodiscard]] auto bind_selection(const Call& call, const Context& context, Group selected) noexcept -> Binding;
	[[nodiscard]] auto players_of(const Context& context, EnumMask mask) noexcept -> std::vector<domain::Player>;
	[[nodiscard]] auto collect(const state::State& state, std::span<const domain::Player> players, utility::EnumMask<domain::Zone> zones) noexcept -> Group;
	[[nodiscard]] auto select(const DecisionDriver& decisions, InvokeMode mode, CardSelectionDecision decision) noexcept -> Task<std::optional<Group>>;

	// ----------------  ----------------

	constexpr utility::EnumMask extra_deck_subtypes
	{
			domain::CardSubtype::FUSION,
			domain::CardSubtype::SYNCHRO,
			domain::CardSubtype::XYZ,
			domain::CardSubtype::LINK,
	};
}
