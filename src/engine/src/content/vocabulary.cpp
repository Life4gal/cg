#include <cg/content/vocabulary.hpp>

#include <algorithm>
#include <format>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/content/types.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	auto Vocabulary::do_register(
		std::string name,
		const dsl::PrimitiveKind kind,
		const bool mutating,
		const utility::EnumMask<dsl::Phase> phases,
		std::vector<dsl::ParamDefinition> params,
		const dsl::TypeId returns,
		std::string doc
	) noexcept -> void
	{
		const auto primitive = dsl::primitive_of(name);
		// 名字表必须与枚举同序
		LIBASSERT_DEBUG_ASSERT(
			primitive != dsl::Primitive::PRIMITIVE_NOT_FOUND && std::to_underlying(primitive) == definitions_.size(),
			"原语注册顺序与名字表错位",
			name
		);

		definitions_.emplace_back(primitive, std::move(name), kind, mutating, phases, std::move(params), returns, std::move(doc));
	}

	auto Vocabulary::do_register(
		std::string name,
		const dsl::PrimitiveKind kind,
		const utility::EnumMask<dsl::Phase> phases,
		std::vector<dsl::ParamDefinition> params,
		const dsl::TypeId returns,
		std::string doc
	) noexcept -> void
	{
		do_register(std::move(name), kind, kind == dsl::PrimitiveKind::ACTION, phases, std::move(params), returns, std::move(doc));
	}

	auto Vocabulary::do_register_all() noexcept -> void
	{
		const auto type_id = [&](const std::string_view name) noexcept -> dsl::TypeId
		{
			const auto* type = types_.find(name);
			return type ? type->id : dsl::TypeId{dsl::TypeId::invalid};
		};

		constexpr utility::EnumMask all_phases
		{
				dsl::Phase::REQUIRE,
				dsl::Phase::COST,
				dsl::Phase::TARGET,
				dsl::Phase::RESOLVE,
				dsl::Phase::STATIC,
		};

		// ---------------- PREDICATE ----------------

		do_register(
			"can_change_to_face_down",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否可以变为里侧守备表示"
		);
		do_register(
			"can_link_summon",
			dsl::PrimitiveKind::PREDICATE,
			{dsl::Phase::REQUIRE},
			{
					{.name = "required_material", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否存在必须使用发动来源作为素材的连接手续"
		);
		do_register(
			"can_normal_summon",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"效果控制者能否以手牌怪兽进行不占次数的通常召唤或盖放,含上级手续"
		);
		do_register(
			"can_synchro_summon",
			dsl::PrimitiveKind::PREDICATE,
			{dsl::Phase::REQUIRE},
			{
					{.name = "required_material", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否存在必须使用发动来源作为素材的同调手续"
		);
		do_register(
			"can_xyz_summon",
			dsl::PrimitiveKind::PREDICATE,
			{dsl::Phase::REQUIRE},
			{},
			type_id("bool"),
			"是否能用自己场上的怪兽进行超量召唤"
		);
		do_register(
			"has_defense",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否有守备力"
		);
		do_register(
			"has_free_main_monster_zone",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{},
			type_id("bool"),
			"效果控制者是否有空的主怪兽区"
		);
		do_register(
			"has_level",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否有等级"
		);
		do_register(
			"has_player_state",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "player", .kind = dsl::ParamDefinition::Value{.type = type_id("player")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
			},
			type_id("bool"),
			"玩家身上有没有这个脚本状态"
		);
		do_register(
			"has_state",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
			},
			type_id("bool"),
			"有没有这个脚本私有状态(不看载荷)"
		);
		do_register(
			"is_archetype",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "archetype", .kind = dsl::ParamDefinition::Value{.type = type_id("archetype")}, .required = true},
			},
			type_id("bool"),
			"卡是否属于指定系列/字段"
		);
		do_register(
			"is_attribute",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "attribute", .kind = dsl::ParamDefinition::Value{.type = type_id("attribute")}, .required = true},
			},
			type_id("bool"),
			"卡是否具有指定属性"
		);
		do_register(
			"is_card_subtype",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "subtype", .kind = dsl::ParamDefinition::Value{.type = type_id("card_subtype")}, .required = true},
			},
			type_id("bool"),
			"卡是否具有指定副种类(normal/effect/tuner/…)"
		);
		do_register(
			"is_card_type",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "card_type", .kind = dsl::ParamDefinition::Value{.type = type_id("card_type")}, .required = true},
			},
			type_id("bool"),
			"卡是否为指定种类(monster/spell/trap)"
		);
		do_register(
			"is_code",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "code", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("bool"),
			"card code predicate"
		);
		do_register(
			"is_face_up",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"卡是否表侧表示"
		);
		do_register(
			"is_in_zone",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
			},
			type_id("bool"),
			"是否位于指定区域"
		);
		do_register(
			"is_level",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "level", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("bool"),
			"是否为指定等级的怪兽"
		);
		do_register(
			"is_printed_unknown",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "property", .kind = dsl::ParamDefinition::Value{.type = type_id("numeric_property")}, .required = true},
			},
			type_id("bool"),
			"仅印刷攻击力或守备力为问号时返回真"
		);
		do_register(
			"is_race",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "race", .kind = dsl::ParamDefinition::Value{.type = type_id("race")}, .required = true},
			},
			type_id("bool"),
			"卡是否具有指定种族"
		);
		do_register(
			"meets_revive_limit",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"怪兽是否满足苏生限制(无需正规召唤或已正规召唤过),不检查空位及其他特殊召唤条件"
		);
		do_register(
			"origin_has_defense",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"原本是否有守备力"
		);
		do_register(
			"origin_has_level",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"原本是否有等级"
		);
		do_register(
			"origin_is_archetype",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "archetype", .kind = dsl::ParamDefinition::Value{.type = type_id("archetype")}, .required = true},
			},
			type_id("bool"),
			"原本卡是否属于指定系列/字段"
		);
		do_register(
			"origin_is_attribute",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "attribute", .kind = dsl::ParamDefinition::Value{.type = type_id("attribute")}, .required = true},
			},
			type_id("bool"),
			"原本卡是否具有指定属性"
		);
		do_register(
			"origin_is_card_subtype",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "subtype", .kind = dsl::ParamDefinition::Value{.type = type_id("card_subtype")}, .required = true},
			},
			type_id("bool"),
			"原本卡是否具有指定副种类(normal/effect/tuner/…)"
		);
		do_register(
			"origin_is_card_type",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "card_type", .kind = dsl::ParamDefinition::Value{.type = type_id("card_type")}, .required = true},
			},
			type_id("bool"),
			"原本卡是否为指定种类(monster/spell/trap)"
		);
		do_register(
			"origin_is_level",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "level", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("bool"),
			"原本是否为指定等级的怪兽"
		);
		do_register(
			"origin_is_race",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "race", .kind = dsl::ParamDefinition::Value{.type = type_id("race")}, .required = true},
			},
			type_id("bool"),
			"原本卡是否具有指定种族"
		);
		do_register(
			"sent_to_graveyard_this_turn",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"是否在本回合被送入墓地"
		);
		do_register(
			"state_card",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
					{.name = "target", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"这个状态的载荷是否就是target"
		);
		do_register(
			"summoned_from_hand",
			dsl::PrimitiveKind::PREDICATE,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("bool"),
			"该卡最近一次召唤是否来自手牌"
		);

		// ---------------- QUERY ----------------

		do_register(
			"attack",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"卡的当前攻击力(原本攻击力 + 数值修饰)"
		);
		do_register(
			"$",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("card"),
			"当前 Scoped 参数的元素(filter/apply_to/召唤素材等)"
		);
		do_register(
			"chain_activation_is_negatable",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("bool"),
			"上一环的发动是否允许无效"
		);
		do_register(
			"chain_exists",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("bool"),
			"是否有直接响应的上一环"
		);
		do_register(
			"chain_is_card_activation",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("bool"),
			"直接上一环是否为魔法或陷阱卡的卡片发动"
		);
		do_register(
			"defense",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"卡的当前守备力(原本守备力 + 数值修饰)"
		);
		do_register(
			"equipped_card",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("card"),
			"被这张卡装备的怪兽(装备卡上下文引用)"
		);
		do_register(
			"event_amount",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("int"),
			"当前事件数值(如 BATTLE_DAMAGE 的伤害)"
		);
		do_register(
			"event_card",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("card"),
			"当前事件关联卡"
		);
		do_register(
			"event_cards",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("group"),
			"当前事件关联的全部卡片"
		);
		do_register(
			"event_player",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("int"),
			"当前事件玩家(0=效果控制者,1=对方)"
		);
		do_register(
			"exists_matching",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
					{.name = "min", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
					{.name = "exclude_source", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
			},
			type_id("bool"),
			"指定玩家范围/区域中是否至少有min张满足过滤的卡"
		);
		do_register(
			"find_cards",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
			},
			type_id("group"),
			"指定玩家范围/区域中满足过滤的全部卡(非取对象)"
		);
		do_register(
			"group_size",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "group", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("int"),
			"组内的卡片数量(空组为0)"
		);
		do_register(
			"level",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"当前等级，超量和连接怪兽无等级"
		);
		do_register(
			"origin_attack",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"卡的原本攻击力，可受设置原本数值的效果改变"
		);
		do_register(
			"origin_defense",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"卡的原本守备力，可受设置原本数值的效果改变"
		);
		do_register(
			"origin_level",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("int"),
			"原本等级，超量和连接怪兽无等级"
		);
		do_register(
			"overlay_count",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"当前附属的超量素材张数"
		);
		do_register(
			"player_state",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "player", .kind = dsl::ParamDefinition::Value{.type = type_id("player")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
			},
			type_id("int"),
			"读玩家级脚本状态;没写过为 0"
		);
		do_register(
			"printed_attack",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"卡牌定义中印刷的攻击力，印刷为 '?' 时无数值"
		);
		do_register(
			"printed_defense",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"卡牌定义中印刷的守备力，印刷为 '?' 或连接怪兽时无数值"
		);
		do_register(
			"printed_level",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"印刷等级"
		);
		do_register(
			"printed_rank",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"印刷阶级"
		);
		do_register(
			"sole_card",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "group", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("card"),
			"取组内唯一的卡(数量不为 1 时处理失败)"
		);
		do_register(
			"state",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
			},
			type_id("int"),
			"读脚本私有状态;没写过或载荷不是整数时0"
		);
		do_register(
			"summon_material_count",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true}},
			type_id("int"),
			"最近一次召唤的直接素材张数"
		);
		do_register(
			"this_card",
			dsl::PrimitiveKind::QUERY,
			all_phases,
			{},
			type_id("card"),
			"效果来源卡(不依赖绑定)"
		);

		// ---------------- SELECT ----------------

		do_register(
			"pick_cost",
			dsl::PrimitiveKind::SELECT,
			{dsl::Phase::COST},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
					{.name = "min", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "max", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
					{.name = "exclude_source", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
			},
			type_id("group"),
			"在指定玩家范围/区域中选择代价(仅COST阶段)"
		);
		do_register(
			"pick_resolution",
			dsl::PrimitiveKind::SELECT,
			{dsl::Phase::RESOLVE},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
					{.name = "min", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "max", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
			},
			type_id("group"),
			"结算时在指定玩家范围/区域中选择(不取对象),无候选时返回空组"
		);
		do_register(
			"pick_target",
			dsl::PrimitiveKind::SELECT,
			{dsl::Phase::TARGET},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "zones", .kind = dsl::ParamDefinition::Value{.type = type_id("zones")}, .required = true},
					{.name = "min", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "max", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
					{.name = "exclude_source", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
			},
			type_id("group"),
			"在指定玩家范围/区域中取对象(仅TARGET阶段)"
		);

		// ---------------- ACTION ----------------

		do_register(
			"add_to_hand",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("void"),
			"加入手牌(如从卡组检索、从墓地回收)"
		);
		do_register(
			"banish",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "face_down", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = true},
			},
			type_id("void"),
			"除外(face_down = 里侧除外)"
		);
		do_register(
			"cannot_activate_effects",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "lifetime", .kind = dsl::ParamDefinition::Value{.type = type_id("state_lifetime")}, .required = true},
			},
			type_id("void"),
			"在有限期内让卡不能发动效果(与效果无效是两回事)"
		);
		do_register(
			"change_attack_target",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"变更进行中攻击的攻击对象"
		);
		do_register(
			"change_position",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "position", .kind = dsl::ParamDefinition::Value{.type = type_id("position")}, .required = true},
			},
			type_id("void"),
			"变更表示形式"
		);
		do_register(
			"destroy",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "reason", .kind = dsl::ParamDefinition::Value{.type = type_id("reason")}, .required = true},
			},
			type_id("void"),
			"破坏组内全部卡"
		);
		do_register(
			"detach_overlay",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST},
			{},
			type_id("void"),
			"取除效果来源的一张超量素材作为代价"
		);
		do_register(
			"discard",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("void"),
			"舍弃(手牌送墓;与 send_to_graveyard 语义不同)"
		);
		do_register(
			"draw",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "count", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("int"),
			"各指定玩家抽 count 张卡，返回实际抽取的总张数"
		);
		do_register(
			"effect_damage",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "amount", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"对指定玩家造成效果伤害"
		);
		do_register(
			"grant_base_numeric_property",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "property", .kind = dsl::ParamDefinition::Value{.type = type_id("base_numeric_property")}, .required = true},
					{.name = "amount", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "lifetime", .kind = dsl::ParamDefinition::Value{.type = type_id("state_lifetime")}, .required = true},
			},
			type_id("void"),
			"在指定期限内设置原本攻击力或守备力"
		);
		do_register(
			"grant_normal_summon",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "consume_turn_limit", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
					{.name = "positions", .kind = dsl::ParamDefinition::Value{.type = type_id("positions")}, .required = false},
					{.name = "optional", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
			},
			type_id("void"),
			"本环处理后进行一次通常召唤,默认不占次数、表侧攻击、可以放过"
		);
		do_register(
			"grant_numeric_property",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "property", .kind = dsl::ParamDefinition::Value{.type = type_id("numeric_property")}, .required = true},
					{.name = "amount", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
					{.name = "lifetime", .kind = dsl::ParamDefinition::Value{.type = type_id("state_lifetime")}, .required = true},
			},
			type_id("void"),
			"在有限期内给卡附加数值修饰(攻击力/守备力等)"
		);
		do_register(
			"link_summon_after_resolution",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "required_material", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"本环处理后立即进行必须使用发动来源作为素材的连接召唤"
		);
		do_register(
			"negate_activation",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"使直接响应的上一环(Chain Link N-1)的发动无效"
		);
		do_register(
			"negate_activation_and_destroy",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"无效上一环的发动,成功后尝试破坏仍与该环关联的来源卡"
		);
		do_register(
			"negate_attack",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"无效进行中的攻击"
		);
		do_register(
			"negate_effect",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"使直接响应的上一环(Chain Link N-1)的效果无效"
		);
		do_register(
			"negate_effect_and_destroy",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"无效上一环的效果,成功后尝试破坏仍与该环关联的来源卡"
		);
		do_register(
			"negate_effects",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "lifetime", .kind = dsl::ParamDefinition::Value{.type = type_id("state_lifetime")}, .required = true},
			},
			type_id("void"),
			"在有限期内让卡的效果无效:发动仍可进行,但结算时什么都不做;持续/静态效果停止适用"
		);
		do_register(
			"negate_summon",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"无效一次召唤:作用于流程层已宣言、尚未成立的召唤"
		);
		do_register(
			"pay_half_life",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST},
			{},
			type_id("void"),
			"支付一半生命值(剩余生命值四舍五入)"
		);
		do_register(
			"pay_life",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST},
			{
					{.name = "amount", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"支付生命值"
		);
		do_register(
			"prevent_attack_this_turn",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"本回合不能攻击(离场或重新召唤时清除)"
		);
		do_register(
			"recover_life",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
					{.name = "amount", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"指定玩家回复生命值"
		);
		do_register(
			"release",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("void"),
			"解放(不视为破坏)"
		);
		do_register(
			"return_to_deck",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "shuffle", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
					{.name = "top", .kind = dsl::ParamDefinition::Value{.type = type_id("bool")}, .required = false},
			},
			type_id("void"),
			"返回卡组(默认洗牌;top = 放到卡组顶)"
		);
		do_register(
			"reveal",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
					{.name = "viewers", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = false},
			},
			type_id("void"),
			"向指定玩家展示卡牌(默认对方);只产生观察信息,不移动卡牌"
		);
		do_register(
			"ritual_summon",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "position", .kind = dsl::ParamDefinition::Value{.type = type_id("position")}, .required = true},
					{.name = "filter", .kind = dsl::ParamDefinition::Scoped{.element = type_id("card"), .type = type_id("bool")}, .required = false},
			},
			type_id("void"),
			"效果驱动的仪式召唤:从手牌选择仪式怪兽与素材,素材送墓后特殊召唤;不开召唤宣言时点"
		);
		do_register(
			"send_to_graveyard",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "cards", .kind = dsl::ParamDefinition::Value{.type = type_id("group")}, .required = true},
			},
			type_id("void"),
			"送入墓地(不触发舍弃;与 discard 语义不同)"
		);
		do_register(
			"set_player_state",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "player", .kind = dsl::ParamDefinition::Value{.type = type_id("player")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
					{.name = "value", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"写玩家级脚本状态;寿命取自声明"
		);
		do_register(
			"set_state",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
					{.name = "value", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"写脚本私有状态(整数值);寿命取自声明"
		);
		do_register(
			"set_state_card",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "key", .kind = dsl::ParamDefinition::Value{.type = type_id("state_key")}, .required = true},
					{.name = "value", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"写脚本私有状态(卡实例引用,如'这个标记是关于哪张卡的')"
		);
		do_register(
			"shuffle_deck",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::COST, dsl::Phase::RESOLVE},
			{
					{.name = "players", .kind = dsl::ParamDefinition::Value{.type = type_id("players")}, .required = true},
			},
			type_id("void"),
			"立即切洗指定玩家的主卡组"
		);
		do_register(
			"special_summon",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
					{.name = "method", .kind = dsl::ParamDefinition::Value{.type = type_id("summon_method")}, .required = true},
					{.name = "positions", .kind = dsl::ParamDefinition::Value{.type = type_id("positions")}, .required = true},
			},
			type_id("void"),
			"特殊召唤,从效果允许的表侧表示中选择合法的表示形式"
		);
		do_register(
			"synchro_summon_after_resolution",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{
					{.name = "required_material", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"本环处理后立即进行必须使用发动来源作为素材的同调召唤"
		);
		do_register(
			"xyz_summon_after_resolution",
			dsl::PrimitiveKind::ACTION,
			{dsl::Phase::RESOLVE},
			{},
			type_id("void"),
			"本环处理后立即用自己场上的怪兽进行超量召唤"
		);

		// ---------------- STATIC ----------------

		do_register(
			"add_attribute",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "attribute", .kind = dsl::ParamDefinition::Value{.type = type_id("attribute")}, .required = true},
			},
			type_id("void"),
			"增加属性(如:也视为暗属性)"
		);
		do_register(
			"add_card_subtype",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "subtype", .kind = dsl::ParamDefinition::Value{.type = type_id("card_subtype")}, .required = true},
			},
			type_id("void"),
			"增加卡牌子类型(如:也视为调整)"
		);
		do_register(
			"add_card_type",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "card_type", .kind = dsl::ParamDefinition::Value{.type = type_id("card_type")}, .required = true},
			},
			type_id("void"),
			"增加卡牌类型(如:也视为怪兽)"
		);
		do_register(
			"add_numeric_property",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "property", .kind = dsl::ParamDefinition::Value{.type = type_id("numeric_property")}, .required = true},
					{.name = "value", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"按数值项增加(如:攻击力上升500)"
		);
		do_register(
			"add_protection",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "protection", .kind = dsl::ParamDefinition::Value{.type = type_id("protection")}, .required = true},
			},
			type_id("void"),
			"给予抗性(如:不会被战斗破坏)"
		);
		do_register(
			"can_attack_directly",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{},
			type_id("void"),
			"可以直接攻击(不要求对方场上没有怪兽)"
		);
		do_register(
			"change_level",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "delta", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"改变等级(增量)"
		);
		do_register(
			"change_name",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "card", .kind = dsl::ParamDefinition::Value{.type = type_id("card")}, .required = true},
			},
			type_id("void"),
			"视为指定卡的卡名"
		);
		do_register(
			"change_name_to_code",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "code", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"把卡名改为指定卡密"
		);
		do_register(
			"remove_card_subtype",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "subtype", .kind = dsl::ParamDefinition::Value{.type = type_id("card_subtype")}, .required = true},
			},
			type_id("void"),
			"移除卡牌子类型(例:在墓地不再视为效果怪兽)"
		);
		do_register(
			"set_base_numeric_property",
			dsl::PrimitiveKind::STATIC,
			{dsl::Phase::STATIC},
			{
					{.name = "property", .kind = dsl::ParamDefinition::Value{.type = type_id("base_numeric_property")}, .required = true},
					{.name = "value", .kind = dsl::ParamDefinition::Value{.type = type_id("int")}, .required = true},
			},
			type_id("void"),
			"设置原本攻击力或守备力，按修饰器顺序由后者覆盖"
		);
	}

	Vocabulary::Vocabulary() noexcept
	{
		do_register_all();
	}

	auto Vocabulary::types() const noexcept -> const TypeRegistry&
	{
		return types_;
	}

	auto Vocabulary::definitions() const noexcept -> const dsl::PrimitiveDefinitions&
	{
		return definitions_;
	}

	auto Vocabulary::find(const dsl::Primitive id) const noexcept -> const dsl::PrimitiveDefinition*
	{
		const auto index = std::to_underlying(id);
		return index < definitions_.size() ? &definitions_[index] : nullptr;
	}

	auto Vocabulary::find(const std::string_view name) const noexcept -> const dsl::PrimitiveDefinition*
	{
		const auto it = std::ranges::find(definitions_, name, &dsl::PrimitiveDefinition::name);
		if (it == definitions_.end())
		{
			return nullptr;
		}

		return &*it;
	}

	auto Vocabulary::empty() const noexcept -> bool
	{
		return definitions_.empty();
	}

	auto Vocabulary::size() const noexcept -> size_type
	{
		return definitions_.size();
	}

	auto Vocabulary::validate() const noexcept -> std::vector<std::string>
	{
		const auto& types = types_;

		std::vector<std::string> errors{};
		if (definitions_.size() != dsl::vocabulary_table.size())
		{
			errors.emplace_back("primitive count does not match the vocabulary table");
		}

		const auto validate = [&](const std::tuple<std::ptrdiff_t, const dsl::PrimitiveDefinition&>& tuple) noexcept -> void
		{
			const auto [primitive, primitive_definition] = tuple;

			if (std::to_underlying(primitive_definition.primitive) != primitive || primitive_definition.primitive == dsl::Primitive::PRIMITIVE_NOT_FOUND)
			{
				errors.push_back(std::format("[{}] unexpected primitive {}", primitive, primitive_definition.name));
			}

			if (primitive_definition.name.empty())
			{
				errors.push_back(std::format("[{}] name empty", primitive));
			}
			if (!types.contains(primitive_definition.returns))
			{
				errors.push_back(std::format("[{}] unregistered return type", primitive));
			}
			if (primitive_definition.phases.empty())
			{
				errors.push_back(std::format("[{}] primitive `{}` has no phase", primitive, primitive_definition.name));
			}
			else if (primitive_definition.kind == dsl::PrimitiveKind::STATIC && !primitive_definition.phases.contains(dsl::Phase::STATIC))
			{
				errors.push_back(std::format("[{}] static primitive `{}` has no STATIC phase", primitive, primitive_definition.name));
			}

			for (const auto [param_index, param]: primitive_definition.params | std::views::enumerate)
			{
				if (param.name.empty())
				{
					errors.push_back(std::format("[{}] empty param name [{}]", primitive, param_index));
				}

				std::visit(
					utility::Overloaded
					{
							[&](const dsl::ParamDefinition::Value& value) noexcept -> void
							{
								if (!types.contains(value.type))
								{
									errors.push_back(std::format("[{}] unregistered param type of {}[{}]", primitive, param.name, param_index));
								}
							},
							[&](const dsl::ParamDefinition::Scoped& scoped) noexcept -> void
							{
								if (!types.contains(scoped.type))
								{
									errors.push_back(std::format("[{}] unregistered param type of {}[{}]", primitive, param.name, param_index));
								}

								if (!types.contains(scoped.element))
								{
									errors.push_back(std::format("[{}] unregistered element type of scoped param `{}`", primitive, param.name));
								}
							},
					},
					param.kind
				);

				if (std::ranges::contains(primitive_definition.params.begin(), primitive_definition.params.begin() + param_index, param.name, &dsl::ParamDefinition::name))
				{
					errors.push_back(std::format("[{}] duplicate param name `{}`", primitive, param.name));
				}

				// 位置槽无空洞:可选参数必须全部位于末尾
				if (!param.required)
				{
					if (const auto it = std::ranges::find(primitive_definition.params.begin() + param_index + 1, primitive_definition.params.end(), true, &dsl::ParamDefinition::required);
						it != primitive_definition.params.end())
					{
						errors.push_back(std::format("[{}] required param `{}` follows optional `{}`", param_index, it->name, param.name));
					}
				}
			}
		};

		std::ranges::for_each(std::views::enumerate(definitions_), validate);

		const auto check_dup = [&]<typename Result>(const std::string_view name, Result dsl::PrimitiveDefinition::* element) noexcept -> void
		{
			std::vector<Result> results{};
			results.reserve(definitions_.size());

			std::ranges::transform(definitions_, std::back_inserter(results), element);
			std::ranges::sort(results);

			for (auto groups = results | std::views::chunk_by(std::ranges::equal_to{});
			     const auto& group: groups)
			{
				if (std::ranges::distance(group) > 1)
				{
					if constexpr (std::is_same_v<Result, dsl::Primitive>)
					{
						errors.push_back(std::format("duplicate primitive {}: {}", name, std::to_underlying(*std::ranges::begin(group))));
					}
					else
					{
						errors.push_back(std::format("duplicate primitive {}: {}", name, *std::ranges::begin(group)));
					}
				}
			}
		};

		check_dup("id", &dsl::PrimitiveDefinition::primitive);
		check_dup("name", &dsl::PrimitiveDefinition::name);

		return errors;
	}
}
