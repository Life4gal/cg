#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>
#include <cg/domain/summon.hpp>

#include <cg/dsl/identity.hpp>
#include <cg/dsl/vocabulary.hpp>

#include <cg/execution/value.hpp>

#include <cg/utility/enum.hpp>

namespace cg::dsl
{
	class Effect;
	class StaticModifier;
}

namespace cg::state
{
	class State;
	class CardInstance;
}

namespace cg::content
{
	class CardSet;
}

namespace cg::execution
{
	class Context;
	class Interpreter;

	// 一次通常召唤的要求(规则基线 + 效果放宽之后的产物)
	// - 按原本等级确定基线,合并许可拓宽的来源,每种可用祭品数保留一条
	class NormalSummonRequirement
	{
	public:
		// dsl::MaterialSpec::size_type
		using size_type = domain::DeckLocation::size_type;

		// 祭品数(0 = 直接通常召唤/盖放)
		size_type tributes;
		// 可用的祭品来源
		utility::EnumMask<domain::SummonMaterialSource> sources;

		[[nodiscard]] constexpr auto operator==(const NormalSummonRequirement&) const noexcept -> bool = default;
	};

	class NormalSummonRequirementList : public std::vector<NormalSummonRequirement>
	{
	public:
		using vector::vector;
	};

	// 有效值:印刷值 + 场上持续效果修正
	class CardStateResolver
	{
	public:
		using effect_stack_type = std::vector<const dsl::Effect*>;

	private:
		// 借用同一局的解释器、状态和脚本集合
		std::reference_wrapper<const Interpreter> interpreter_;
		std::reference_wrapper<const state::State> state_;
		std::reference_wrapper<const content::CardSet> card_set_;

		// 正在求值 apply_to/condition 的静态效果和召唤许可,递归查询时跳过它们
		// 单实例共享的递归守卫(靠 RAII 作用域配对),没有对外输出;
		// 求值期间再发起一次求值(投影执行/嵌套判定)会共用同一个栈。
		// 将来若出现并发求值,改成随 Context 传递的栈。
		mutable effect_stack_type active_effects_;

		// 收集作用于目标卡的静态修饰(已通过 apply_to/condition 筛选)
		[[nodiscard]] auto collect_static_modifiers(const state::CardInstance& card) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>;
		// 检查有没有指定静态修饰(任意命中即可)
		[[nodiscard]] auto contains_static_modifier(const state::CardInstance& card, utility::EnumMask<dsl::Primitive> primitives) const noexcept -> bool;
		// 检查有没有指定静态修饰(任意命中即可)
		[[nodiscard]] auto contains_static_modifier(const state::CardInstance& card, dsl::Primitive primitive) const noexcept -> bool;
		// 获取指定静态修饰
		// 空: 没有指定的静态修饰
		// 一个: 恰好一个指定类型的效果影响
		// 多个: 多个相同类型的效果影响
		[[nodiscard]] auto select_static_modifier(
			const state::CardInstance& card,
			utility::EnumMask<dsl::Primitive> primitives
		) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>;
		// 获取指定静态修饰
		// 空: 没有指定的静态修饰
		// 一个: 恰好一个指定类型的效果影响
		// 多个: 多个相同类型的效果影响
		[[nodiscard]] auto select_static_modifier(const state::CardInstance& card, dsl::Primitive primitive) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>;

		[[nodiscard]] auto static_code(const state::CardInstance& card, Context& context) const noexcept -> std::optional<domain::CardCode>;
		[[nodiscard]] auto static_card_types(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardType>;
		[[nodiscard]] auto static_card_subtypes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardSubtype>;
		[[nodiscard]] auto static_removed_card_subtypes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardSubtype>;
		[[nodiscard]] auto static_attributes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::Attribute>;
		[[nodiscard]] auto static_level_bonus(const state::CardInstance& card, Context& context) const noexcept -> Integer::value_type;
		[[nodiscard]] auto static_numeric_bonus(const state::CardInstance& card, domain::NumericProperty property, Context& context) const noexcept -> Integer::value_type;
		[[nodiscard]] auto static_protections(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::Protection>;

		// 是否拥有某个静态修饰(只判存在;如"可以直接攻击")

	public:
		CardStateResolver(const Interpreter& interpreter, const state::State& state, const content::CardSet& card_set) noexcept;

		// ================================================================
		// 有效值 -- 印刷值 + 场上静态修饰
		// - 所有接口都先取印刷值,再叠加 StaticEffect 的修饰
		// - 身份未知(里侧/未加载)时按印刷值缺省处理,见各接口注释
		// ================================================================

		// 获取卡密 = 印刷值 + 静态修饰
		[[nodiscard]] auto effective_code(const state::CardInstance& card) const noexcept -> domain::CardCode;

		// 检查包含卡密 = 印刷值 + 静态修饰
		[[nodiscard]] auto has_code(const state::CardInstance& card, domain::CardCode code) const noexcept -> bool;

		// 获取类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto card_types(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardType>;

		// 检查是否包含指定类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_card_type(const state::CardInstance& card, domain::CardType type) const noexcept -> bool;

		// 检查是否包含指定类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_card_types(const state::CardInstance& card, utility::EnumMask<domain::CardType> types) const noexcept -> bool;

		// =======================
		// ---- 子类型 ----
		// =======================

		// 获取子类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto card_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>;

		// 检查是否包含指定子类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_card_subtype(const state::CardInstance& card, domain::CardSubtype subtype) const noexcept -> bool;

		// 检查是否包含指定子类型 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_card_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;

		// =======================
		// ---- 属性 / 种族 ----
		// =======================

		// 获取属性 = 印刷值 + 静态修饰
		[[nodiscard]] auto attributes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Attribute>;

		// 检查是否包含指定属性 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_attribute(const state::CardInstance& card, domain::Attribute attribute) const noexcept -> bool;

		// 获取种族
		// 目前没有多种族的情况,不过加上也无所谓(保持格式一致)
		[[nodiscard]] auto races(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Race>;

		// 检查是否是指定种族
		[[nodiscard]] auto contains_race(const state::CardInstance& card, domain::Race race) const noexcept -> bool;

		// =======================
		// ---- 等级 / 攻守 ----
		// =======================

		// 获取等级/阶级 = 印刷值 + 静态修饰
		[[nodiscard]] auto level(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::LevelRank>;

		// 获取攻击力 = 印刷值 + 静态修饰
		[[nodiscard]] auto attack(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>;

		// 获取守备力 = 印刷值 + 静态修饰
		[[nodiscard]] auto defense(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>;

		// =======================
		// ---- 系列 / 防护 ----
		// =======================

		// 检查是否包含指定系列/字段 = 印刷值 + 静态修饰
		[[nodiscard]] auto has_archetype(const state::CardInstance& card, dsl::ArchetypeId archetype) const noexcept -> bool;

		// 获取防护能力 = 印刷值 + 静态修饰
		[[nodiscard]] auto protections(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Protection>;

		// 检查是否包含指定防护 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_protection(const state::CardInstance& card, domain::Protection protection) const noexcept -> bool;

		// 检查是否包含指定防护 = 印刷值 + 静态修饰
		[[nodiscard]] auto contains_protections(const state::CardInstance& card, utility::EnumMask<domain::Protection> protections) const noexcept -> bool;

		// =======================
		// ---- 能力 ----
		// =======================

		// 能否直接攻击(不要求对方场上没有怪兽)
		[[nodiscard]] auto can_attack_directly(const state::CardInstance& card) const noexcept -> bool;

		// 按召唤玩家求值这张怪兽的召唤许可,包括在对方回合进行的召唤
		[[nodiscard]] auto normal_summon_requirements(domain::Player player, state::reference_slot_type card) const noexcept -> NormalSummonRequirementList;

		// ================================================================
		// 印刷值 -- 假定身份已知
		// ================================================================

		// 卡牌类型
		[[nodiscard]] auto origin_kind(const state::CardInstance& card) const noexcept -> domain::CardType;

		// 是否是指定卡类型
		[[nodiscard]] auto origin_is_card_type(const state::CardInstance& card, domain::CardType type) const noexcept -> bool;
		[[nodiscard]] auto origin_is_monster_card(const state::CardInstance& card) const noexcept -> bool;
		[[nodiscard]] auto origin_is_spell_card(const state::CardInstance& card) const noexcept -> bool;
		[[nodiscard]] auto origin_is_trap_card(const state::CardInstance& card) const noexcept -> bool;

		// 卡牌子类型
		[[nodiscard]] auto origin_card_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>;

		// 是否是指定卡子类型
		[[nodiscard]] auto origin_is_card_subtype(const state::CardInstance& card, domain::CardSubtype subtype) const noexcept -> bool;
		[[nodiscard]] auto origin_is_card_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;

		// 属性 -- 假定是怪兽卡
		[[nodiscard]] auto origin_attribute(const state::CardInstance& card) const noexcept -> domain::Attribute;
		[[nodiscard]] auto origin_is_attribute(const state::CardInstance& card, domain::Attribute attribute) const noexcept -> bool;

		// 种族 -- 假定是怪兽卡
		[[nodiscard]] auto origin_race(const state::CardInstance& card) const noexcept -> domain::Race;
		[[nodiscard]] auto origin_is_race(const state::CardInstance& card, domain::Race race) const noexcept -> bool;

		// 等级/阶级 -- 假定是怪兽卡
		[[nodiscard]] auto origin_level(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::LevelRank>;
		[[nodiscard]] auto origin_is_level(const state::CardInstance& card, std::underlying_type_t<domain::LevelRank> level) const noexcept -> bool;

		// 攻击力 -- 假定是怪兽卡
		[[nodiscard]] auto origin_attack(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>;
		[[nodiscard]] auto origin_is_attack(const state::CardInstance& card, std::underlying_type_t<domain::AttackDefense> attack) const noexcept -> bool;

		// 守备力 -- 假定是怪兽卡
		[[nodiscard]] auto origin_defense(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>;
		[[nodiscard]] auto origin_is_defense(const state::CardInstance& card, std::underlying_type_t<domain::AttackDefense> defense) const noexcept -> bool;

		// 灵摆刻度 -- 假定是灵摆怪兽
		[[nodiscard]] auto origin_has_pendulum_scale(const state::CardInstance& card) const noexcept -> bool;
		[[nodiscard]] auto origin_pendulum_scale(const state::CardInstance& card) const noexcept -> dsl::CardIdentity::Monster::PendulumScale;
		[[nodiscard]] auto origin_is_pendulum_scale(const state::CardInstance& card, domain::PendulumSide side, std::underlying_type_t<domain::PendulumScale> scale) const noexcept -> bool;

		// 连接标记 -- 假定是连接怪兽
		[[nodiscard]] auto origin_has_link_marker(const state::CardInstance& card) const noexcept -> bool;
		[[nodiscard]] auto origin_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>;
		[[nodiscard]] auto origin_contains_link_marker(const state::CardInstance& card, domain::LinkMarker mark) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> marks) const noexcept -> bool;

		// 是否属于指定系列/字段
		[[nodiscard]] auto origin_has_archetype(const state::CardInstance& card, dsl::ArchetypeId archetype) const noexcept -> bool;
	};
}
