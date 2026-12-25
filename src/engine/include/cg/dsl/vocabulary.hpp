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
		// 按 PrimitiveKind 分组,组内按枚举名称排序(字母顺序),名字表与此顺序一一对应

		// ---------------- PREDICATE ----------------

		CAN_CHANGE_TO_FACE_DOWN = 0,
		CAN_LINK_SUMMON,
		CAN_NORMAL_SUMMON,
		CAN_SYNCHRO_SUMMON,
		CAN_XYZ_SUMMON,
		HAS_DEFENSE,
		HAS_FREE_MAIN_MONSTER_ZONE,
		HAS_LEVEL,
		HAS_PLAYER_STATE,
		HAS_STATE,
		IS_ARCHETYPE,
		IS_ATTRIBUTE,
		IS_CARD_SUBTYPE,
		IS_CARD_TYPE,
		IS_CODE,
		IS_FACE_UP,
		IS_IN_ZONE,
		IS_LEVEL,
		IS_PRINTED_UNKNOWN,
		IS_RACE,
		MEETS_REVIVE_LIMIT,
		ORIGIN_HAS_DEFENSE,
		ORIGIN_HAS_LEVEL,
		ORIGIN_IS_ARCHETYPE,
		ORIGIN_IS_ATTRIBUTE,
		ORIGIN_IS_CARD_SUBTYPE,
		ORIGIN_IS_CARD_TYPE,
		ORIGIN_IS_LEVEL,
		ORIGIN_IS_RACE,
		SENT_TO_GRAVEYARD_THIS_TURN,
		STATE_CARD,
		SUMMONED_FROM_HAND,

		// ---------------- QUERY ----------------

		ATTACK,
		CANDIDATE_CARD,
		CHAIN_ACTIVATION_IS_NEGATABLE,
		CHAIN_EXISTS,
		CHAIN_IS_CARD_ACTIVATION,
		DEFENSE,
		EQUIPPED_CARD,
		EVENT_AMOUNT,
		EVENT_CARD,
		EVENT_CARDS,
		EVENT_PLAYER,
		EXISTS_MATCHING,
		FIND_CARDS,
		GROUP_SIZE,
		LEVEL,
		ORIGIN_ATTACK,
		ORIGIN_DEFENSE,
		ORIGIN_LEVEL,
		OVERLAY_COUNT,
		PLAYER_STATE,
		PRINTED_ATTACK,
		PRINTED_DEFENSE,
		PRINTED_LEVEL,
		PRINTED_RANK,
		SOLE_CARD,
		STATE,
		SUMMON_MATERIAL_COUNT,
		THIS_CARD,

		// ---------------- SELECT ----------------

		PICK_COST,
		PICK_RESOLUTION,
		PICK_TARGET,

		// ---------------- ACTION ----------------

		ADD_TO_HAND,
		BANISH,
		CANNOT_ACTIVATE_EFFECTS,
		CHANGE_ATTACK_TARGET,
		CHANGE_POSITION,
		DESTROY,
		DETACH_OVERLAY,
		DISCARD,
		DRAW,
		EFFECT_DAMAGE,
		GRANT_BASE_NUMERIC_PROPERTY,
		GRANT_NORMAL_SUMMON,
		GRANT_NUMERIC_PROPERTY,
		LINK_SUMMON_AFTER_RESOLUTION,
		NEGATE_ACTIVATION,
		NEGATE_ACTIVATION_AND_DESTROY,
		NEGATE_ATTACK,
		NEGATE_EFFECT,
		NEGATE_EFFECT_AND_DESTROY,
		NEGATE_EFFECTS,
		NEGATE_SUMMON,
		PAY_HALF_LIFE,
		PAY_LIFE,
		PREVENT_ATTACK_THIS_TURN,
		RECOVER_LIFE,
		RELEASE,
		RETURN_TO_DECK,
		REVEAL,
		RITUAL_SUMMON,
		SEND_TO_GRAVEYARD,
		SET_PLAYER_STATE,
		SET_STATE,
		SET_STATE_CARD,
		SHUFFLE_DECK,
		SPECIAL_SUMMON,
		SYNCHRO_SUMMON_AFTER_RESOLUTION,
		XYZ_SUMMON_AFTER_RESOLUTION,

		// ---------------- STATIC ----------------

		ADD_ATTRIBUTE,
		ADD_CARD_SUBTYPE,
		ADD_CARD_TYPE,
		ADD_NUMERIC_PROPERTY,
		ADD_PROTECTION,
		CAN_ATTACK_DIRECTLY,
		CHANGE_LEVEL,
		CHANGE_NAME,
		CHANGE_NAME_TO_CODE,
		REMOVE_CARD_SUBTYPE,
		SET_BASE_NUMERIC_PROPERTY,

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
	constexpr auto vocabulary_table = [] noexcept -> auto
	{
		using std::string_view_literals::operator ""sv;

		return std::array
		{
				// ---------------- PREDICATE ----------------

				"can_change_to_face_down"sv,
				"can_link_summon"sv,
				"can_normal_summon"sv,
				"can_synchro_summon"sv,
				"can_xyz_summon"sv,
				"has_defense"sv,
				"has_free_main_monster_zone"sv,
				"has_level"sv,
				"has_player_state"sv,
				"has_state"sv,
				"is_archetype"sv,
				"is_attribute"sv,
				"is_card_subtype"sv,
				"is_card_type"sv,
				"is_code"sv,
				"is_face_up"sv,
				"is_in_zone"sv,
				"is_level"sv,
				"is_printed_unknown"sv,
				"is_race"sv,
				"meets_revive_limit"sv,
				"origin_has_defense"sv,
				"origin_has_level"sv,
				"origin_is_archetype"sv,
				"origin_is_attribute"sv,
				"origin_is_card_subtype"sv,
				"origin_is_card_type"sv,
				"origin_is_level"sv,
				"origin_is_race"sv,
				"sent_to_graveyard_this_turn"sv,
				"state_card"sv,
				"summoned_from_hand"sv,

				// ---------------- QUERY ----------------

				"attack"sv,
				// CANDIDATE_CARD
				"$"sv,
				"chain_activation_is_negatable"sv,
				"chain_exists"sv,
				"chain_is_card_activation"sv,
				"defense"sv,
				"equipped_card"sv,
				"event_amount"sv,
				"event_card"sv,
				"event_cards"sv,
				"event_player"sv,
				"exists_matching"sv,
				"find_cards"sv,
				"group_size"sv,
				"level"sv,
				"origin_attack"sv,
				"origin_defense"sv,
				"origin_level"sv,
				"overlay_count"sv,
				"player_state"sv,
				"printed_attack"sv,
				"printed_defense"sv,
				"printed_level"sv,
				"printed_rank"sv,
				"sole_card"sv,
				"state"sv,
				"summon_material_count"sv,
				"this_card"sv,

				// ---------------- SELECT ----------------

				"pick_cost"sv,
				"pick_resolution"sv,
				"pick_target"sv,

				// ---------------- ACTION ----------------

				"add_to_hand"sv,
				"banish"sv,
				"cannot_activate_effects"sv,
				"change_attack_target"sv,
				"change_position"sv,
				"destroy"sv,
				"detach_overlay"sv,
				"discard"sv,
				"draw"sv,
				"effect_damage"sv,
				"grant_base_numeric_property"sv,
				"grant_normal_summon"sv,
				"grant_numeric_property"sv,
				"link_summon_after_resolution"sv,
				"negate_activation"sv,
				"negate_activation_and_destroy"sv,
				"negate_attack"sv,
				"negate_effect"sv,
				"negate_effect_and_destroy"sv,
				"negate_effects"sv,
				"negate_summon"sv,
				"pay_half_life"sv,
				"pay_life"sv,
				"prevent_attack_this_turn"sv,
				"recover_life"sv,
				"release"sv,
				"return_to_deck"sv,
				"reveal"sv,
				"ritual_summon"sv,
				"send_to_graveyard"sv,
				"set_player_state"sv,
				"set_state"sv,
				"set_state_card"sv,
				"shuffle_deck"sv,
				"special_summon"sv,
				"synchro_summon_after_resolution"sv,
				"xyz_summon_after_resolution"sv,

				// ---------------- STATIC ----------------

				"add_attribute"sv,
				"add_card_subtype"sv,
				"add_card_type"sv,
				"add_numeric_property"sv,
				"add_protection"sv,
				"can_attack_directly"sv,
				"change_level"sv,
				"change_name"sv,
				"change_name_to_code"sv,
				"remove_card_subtype"sv,
				"set_base_numeric_property"sv,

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
