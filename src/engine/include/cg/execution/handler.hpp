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

	handler_type is_code;
	handler_type is_card_type;
	handler_type origin_is_card_type;
	handler_type is_card_subtype;
	handler_type origin_is_card_subtype;
	handler_type is_attribute;
	handler_type origin_is_attribute;
	handler_type is_race;
	handler_type origin_is_race;
	handler_type is_archetype;
	handler_type origin_is_archetype;
	handler_type has_level;
	handler_type origin_has_level;
	handler_type is_level;
	handler_type origin_is_level;
	handler_type has_defense;
	handler_type origin_has_defense;
	handler_type can_change_to_face_down;
	handler_type is_in_zone;
	handler_type is_face_up;
	handler_type sent_to_graveyard_this_turn;
	handler_type summoned_from_hand;
	handler_type level;
	handler_type origin_level;
	handler_type attack;
	handler_type origin_attack;
	handler_type defense;
	handler_type origin_defense;
	handler_type this_card;
	handler_type candidate_card;
	handler_type event_card;
	handler_type event_cards;
	handler_type event_amount;
	handler_type event_player;
	handler_type group_size;
	handler_type sole_card;
	handler_type equipped_card;

	[[nodiscard]] auto selection_options(const Call& call, Context& context) noexcept -> std::optional<CardSelectionOptions>;
	// 复核已选实例,只对本次提交的组求值筛选条件
	[[nodiscard]] auto accepts_selection(const Call& call, Context& context, const Group& selected) noexcept -> bool;
	[[nodiscard]] auto bind_selection(const Call& call, const Context& context, Group selected) noexcept -> Binding;
	[[nodiscard]] auto players_of(const Context& context, EnumMask mask) noexcept -> std::vector<domain::Player>;
	[[nodiscard]] auto collect(const state::State& state, std::span<const domain::Player> players, utility::EnumMask<domain::Zone> zones) noexcept -> Group;
	[[nodiscard]] auto select(const DecisionDriver& decisions, InvokeMode mode, CardSelectionDecision decision) noexcept -> Task<std::optional<Group>>;

	handler_type find_cards;
	handler_type exists_matching;
	interactive_handler_type pick;

	handler_type discard;
	handler_type reveal;
	handler_type send_to_graveyard;
	handler_type return_to_deck;
	handler_type shuffle_deck;
	handler_type release;
	action_handler_type draw;
	handler_type add_to_hand;
	handler_type banish;
	handler_type change_position;

	handler_type has_free_main_monster_zone;
	handler_type can_normal_summon;
	handler_type can_synchro_summon;
	handler_type meets_revive_limit;
	handler_type grant_normal_summon;
	handler_type synchro_summon_after_resolution;
	interactive_handler_type special_summon;
	interactive_handler_type ritual_summon;
	handler_type negate_summon;

	handler_type chain_exists;
	handler_type chain_is_card_activation;
	handler_type destroy;
	handler_type negate_activation;
	handler_type negate_activation_and_destroy;
	handler_type negate_effect;
	handler_type negate_effect_and_destroy;
	handler_type change_attack_target;
	handler_type negate_attack;

	action_handler_type effect_damage;
	handler_type recover_life;
	handler_type pay_life;
	handler_type pay_half_life;

	handler_type has_state;
	handler_type card_state;
	handler_type state_card;
	handler_type has_player_state;
	handler_type player_state;
	handler_type set_state;
	handler_type set_state_card;
	handler_type set_player_state;
	handler_type grant_numeric_property;
	handler_type negate_effects;
	handler_type cannot_activate_effects;
	handler_type prevent_attack_this_turn;

	template<typename T>
	[[nodiscard]] auto to_enum_mask(const EnumMask mask) noexcept -> utility::EnumMask<T>
	{
		return utility::EnumMask<T>{static_cast<typename utility::EnumMask<T>::value_type>(mask)};
	}

	constexpr utility::EnumMask extra_deck_subtypes
	{
			domain::CardSubtype::FUSION,
			domain::CardSubtype::SYNCHRO,
			domain::CardSubtype::XYZ,
			domain::CardSubtype::LINK,
	};
}
