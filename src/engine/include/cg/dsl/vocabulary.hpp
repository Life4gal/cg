#pragma once

#include <array>
#include <string>
#include <vector>
#include <variant>

#include <cg/dsl/types.hpp>

#include <cg/utility/enum.hpp>

namespace cg::dsl
{
	// ==================================================================================================================================================================================
	// 定义
	// ==================================================================================================================================================================================

	// 原语表
	enum class Primitive : std::uint8_t
	{
		// ---------------- 谓词/查询 ----------------

		IS_CODE = 0,
		IS_CARD_TYPE,
		ORIGIN_IS_CARD_TYPE,
		IS_CARD_SUBTYPE,
		ORIGIN_IS_CARD_SUBTYPE,
		IS_ARCHETYPE,
		ORIGIN_IS_ARCHETYPE,
		IS_ATTRIBUTE,
		ORIGIN_IS_ATTRIBUTE,
		IS_RACE,
		ORIGIN_IS_RACE,
		HAS_LEVEL,
		ORIGIN_HAS_LEVEL,
		IS_LEVEL,
		ORIGIN_IS_LEVEL,
		HAS_DEFENSE,
		ORIGIN_HAS_DEFENSE,
		CAN_CHANGE_TO_FACE_DOWN,
		IS_IN_ZONE,
		IS_FACE_UP,
		HAS_FREE_MAIN_MONSTER_ZONE,
		CAN_NORMAL_SUMMON,
		CAN_SYNCHRO_SUMMON,
		MEETS_REVIVE_LIMIT,
		SENT_TO_GRAVEYARD_THIS_TURN,
		SUMMONED_FROM_HAND,

		// ---------------- 区域查询(非取对象) ----------------

		FIND_CARDS,
		EXISTS_MATCHING,
		ATTACK,
		DEFENSE,
		ORIGIN_ATTACK,
		ORIGIN_DEFENSE,
		LEVEL,
		ORIGIN_LEVEL,
		GROUP_SIZE,
		SOLE_CARD,
		THIS_CARD,
		CANDIDATE_CARD,
		CHAIN_EXISTS,
		CHAIN_IS_CARD_ACTIVATION,
		EVENT_CARD,
		EVENT_CARDS,
		EVENT_AMOUNT,
		EVENT_PLAYER,
		EQUIPPED_CARD,

		// ---------------- 选择 ----------------

		PICK_COST,
		PICK_TARGET,
		PICK_RESOLUTION,

		// ---------------- 动作 ----------------

		DESTROY,
		NEGATE_ACTIVATION,
		NEGATE_ACTIVATION_AND_DESTROY,
		NEGATE_EFFECT,
		NEGATE_EFFECT_AND_DESTROY,
		NEGATE_SUMMON,
		SPECIAL_SUMMON,
		RITUAL_SUMMON,
		DISCARD,
		REVEAL,
		RELEASE,
		PAY_LIFE,
		PAY_HALF_LIFE,
		SEND_TO_GRAVEYARD,
		RETURN_TO_DECK,
		SHUFFLE_DECK,
		DRAW,
		ADD_TO_HAND,
		BANISH,
		CHANGE_POSITION,
		PREVENT_ATTACK_THIS_TURN,
		GRANT_NORMAL_SUMMON,
		SYNCHRO_SUMMON_AFTER_RESOLUTION,
		EFFECT_DAMAGE,
		RECOVER_LIFE,
		CHANGE_ATTACK_TARGET,
		NEGATE_ATTACK,

		// ---------------- 静态修饰符 ----------------

		CHANGE_NAME,
		CHANGE_NAME_TO_CODE,
		ADD_CARD_TYPE,
		ADD_CARD_SUBTYPE,
		REMOVE_CARD_SUBTYPE,
		ADD_ATTRIBUTE,
		CHANGE_LEVEL,
		ADD_NUMERIC_PROPERTY,
		ADD_PROTECTION,
		CAN_ATTACK_DIRECTLY,
		SET_STATE,
		SET_STATE_CARD,
		HAS_STATE,
		STATE,
		STATE_CARD,
		SET_PLAYER_STATE,
		HAS_PLAYER_STATE,
		PLAYER_STATE,
		GRANT_NUMERIC_PROPERTY,
		NEGATE_EFFECTS,
		CANNOT_ACTIVATE_EFFECTS,

		// ---------------- 不存在(找不到名字代表的原语) ----------------

		PRIMITIVE_NOT_FOUND,
	};

	enum class Phase : std::uint8_t
	{
		// 检查是否满足条件
		REQUIRE,
		// 支付代价
		COST,
		// 选择对象
		TARGET,
		// 解析/处理
		RESOLVE,
		// 静态修饰符(非连锁段)
		STATIC,
	};

	enum class PrimitiveKind : std::uint8_t
	{
		// 条件过滤 -- 如检查属性/种族
		PREDICATE,
		// 查询状态 -- 如查询当前攻击力
		QUERY,
		// 选择 -- 如选择一个区域,选择一张卡牌
		SELECT,
		// 行为 -- 如进行特殊召唤
		ACTION,
		// 控制 -- 执行类控制原语(If/ForEach/Guard/连词为语法,不占此类)
		CONTROL,
		// 静态修饰符(非连锁段)
		STATIC,
	};

	class ParamDefinition
	{
	public:
		// 普通值参数:一个表达式
		class Value
		{
		public:
			TypeId type;

			[[nodiscard]] constexpr auto operator==(const Value&) const -> bool = default;
		};

		// 作用域参数:表达式在一个 scoped 元素的作用域内求值
		// - element = 当前元素的类型;表达式内用 `$` 原语读取
		// - type    = 表达式类型(过滤/条件 = bool;投影/映射 = 任意结果类型)
		class Scoped
		{
		public:
			TypeId element;
			TypeId type;

			[[nodiscard]] constexpr auto operator==(const Scoped&) const -> bool = default;
		};

		// 参数形态
		class Kind : public std::variant<Value, Scoped> {};

		// 参数名(仅诊断/生成视图;调用处为位置参数)
		std::string name;
		// 参数形态(普通值/作用域内求值)
		Kind kind;
		// 是否必须提供
		bool required;

		[[nodiscard]] constexpr auto operator==(const ParamDefinition&) const -> bool = default;
	};

	class PrimitiveDefinition
	{
	public:
		Primitive primitive;
		// 规范名(表示层按此名解析;如"destroy")
		std::string name;
		// 类型
		PrimitiveKind kind;
		// 是否改变状态
		bool mutating;
		// 允许出现的阶段
		utility::EnumMask<Phase> phases;
		// 参数定义
		std::vector<ParamDefinition> params;
		// 返回值类型(无返回值 = ValueClass::VOID类型id)
		TypeId returns;

		// 说明(自由文本)
		std::string doc;

		[[nodiscard]] constexpr auto operator==(const PrimitiveDefinition&) const -> bool = default;
	};

	class PrimitiveDefinitions : public std::vector<PrimitiveDefinition>
	{
	public:
		using vector::vector;
	};

	// ==================================================================================================================================================================================
	// 常量
	// ==================================================================================================================================================================================

	// 名字表:下标 = PrimitiveId(与上面的枚举顺序一一对应)
	constexpr auto vocabulary_table = [] noexcept
	{
		using std::string_view_literals::operator ""sv;

		return std::array
		{
				// ---------------- 谓词/查询 ----------------

				"is_code"sv,
				"is_card_type"sv,
				"origin_is_card_type"sv,
				"is_card_subtype"sv,
				"origin_is_card_subtype"sv,
				"is_archetype"sv,
				"origin_is_archetype"sv,
				"is_attribute"sv,
				"origin_is_attribute"sv,
				"is_race"sv,
				"origin_is_race"sv,
				"has_level"sv,
				"origin_has_level"sv,
				"is_level"sv,
				"origin_is_level"sv,
				"has_defense"sv,
				"origin_has_defense"sv,
				"can_change_to_face_down"sv,
				"is_in_zone"sv,
				"is_face_up"sv,
				"has_free_main_monster_zone"sv,
				"can_normal_summon"sv,
				"can_synchro_summon"sv,
				"meets_revive_limit"sv,
				"sent_to_graveyard_this_turn"sv,
				"summoned_from_hand"sv,

				// ---------------- 区域查询(非取对象) ----------------

				"find_cards"sv,
				"exists_matching"sv,
				"attack"sv,
				"defense"sv,
				"origin_attack"sv,
				"origin_defense"sv,
				"level"sv,
				"origin_level"sv,
				"group_size"sv,
				"sole_card"sv,
				"this_card"sv,
				"$"sv,
				"chain_exists"sv,
				"chain_is_card_activation"sv,
				"event_card"sv,
				"event_cards"sv,
				"event_amount"sv,
				"event_player"sv,
				"equipped_card"sv,

				// ---------------- 选择 ----------------

				"pick_cost"sv,
				"pick_target"sv,
				"pick_resolution"sv,

				// ---------------- 动作 ----------------

				"destroy"sv,
				"negate_activation"sv,
				"negate_activation_and_destroy"sv,
				"negate_effect"sv,
				"negate_effect_and_destroy"sv,
				"negate_summon"sv,
				"special_summon"sv,
				"ritual_summon"sv,
				"discard"sv,
				"reveal"sv,
				"release"sv,
				"pay_life"sv,
				"pay_half_life"sv,
				"send_to_graveyard"sv,
				"return_to_deck"sv,
				"shuffle_deck"sv,
				"draw"sv,
				"add_to_hand"sv,
				"banish"sv,
				"change_position"sv,
				"prevent_attack_this_turn"sv,
				"grant_normal_summon"sv,
				"synchro_summon_after_resolution"sv,
				"effect_damage"sv,
				"recover_life"sv,
				"change_attack_target"sv,
				"negate_attack"sv,

				// ---------------- 静态修饰符 ----------------

				"change_name"sv,
				"change_name_to_code"sv,
				"add_card_type"sv,
				"add_card_subtype"sv,
				"remove_card_subtype"sv,
				"add_attribute"sv,
				"change_level"sv,
				"add_numeric_property"sv,
				"add_protection"sv,
				"can_attack_directly"sv,
				"set_state"sv,
				"set_state_card"sv,
				"has_state"sv,
				"state"sv,
				"state_card"sv,
				"set_player_state"sv,
				"has_player_state"sv,
				"player_state"sv,
				"grant_numeric_property"sv,
				"negate_effects"sv,
				"cannot_activate_effects"sv,

				// ----------------  ----------------
		};
	}();

	static_assert(vocabulary_table.size() == static_cast<std::size_t>(Primitive::PRIMITIVE_NOT_FOUND), "原语枚举与名字表必须一一对应");

	// ==================================================================================================================================================================================
	// 函数
	// ==================================================================================================================================================================================

	[[nodiscard]] constexpr auto primitive_name(const Primitive primitive) noexcept -> std::string_view
	{
		return vocabulary_table[static_cast<std::size_t>(primitive)];
	}

	// 名字 → ID;表里没有返回无效ID
	[[nodiscard]] constexpr auto primitive_of(const std::string_view name) noexcept -> Primitive
	{
		for (std::size_t index = 0; index < vocabulary_table.size(); ++index)
		{
			if (vocabulary_table[index] == name)
			{
				return static_cast<Primitive>(index);
			}
		}

		return Primitive::PRIMITIVE_NOT_FOUND;
	}
}
