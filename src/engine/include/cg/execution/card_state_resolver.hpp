#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>

#include <cg/dsl/identity.hpp>
#include <cg/dsl/vocabulary.hpp>

#include <cg/execution/value.hpp>
#include <cg/execution/summon/normal_summon_requirement.hpp>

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

	// 按需解析卡牌身份、原本数值和当前数值
	class CardStateResolver
	{
	public:
		using effect_stack_type = std::vector<const dsl::Effect*>;

	private:
		// 借用同一局的解释器、状态和脚本集合
		std::reference_wrapper<const Interpreter> interpreter_;
		std::reference_wrapper<const state::State> state_;
		std::reference_wrapper<const content::CardSet> card_set_;

		// 正在求值适用条件、数值参数的静态效果和召唤许可,递归查询时跳过它们
		// 单实例共享的递归守卫(靠 RAII 作用域配对),没有对外输出;
		// 求值期间再发起一次求值(投影执行/嵌套判定)会共用同一个栈
		// 将来若出现并发求值,改成随 Context 传递的栈
		mutable effect_stack_type active_effects_;

		// 在效果来源的上下文和递归守卫内求值,只检查所需的修饰
		template<typename Visitor>
			requires std::is_invocable_v<Visitor, dsl::Primitive, const std::vector<Value>&>
		auto visit_static_modifiers(const state::CardInstance& card, utility::EnumMask<dsl::Primitive> filter, Visitor visitor) const noexcept -> void;

		template<typename Enum>
		[[nodiscard]] auto static_flags(const state::CardInstance& card, dsl::Primitive primitive) const noexcept -> utility::EnumMask<Enum>;

		[[nodiscard]] auto find_identity(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity*;
		[[nodiscard]] auto query_base_numeric_property(
			const state::CardInstance& card,
			domain::BaseNumericProperty property,
			bool effective
		) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;

	public:
		CardStateResolver(const Interpreter& interpreter, const state::State& state, const content::CardSet& card_set) noexcept;

		// ================================================================
		// 印刷值 -- 卡面上的数据,不会被任意形式更改,未知值保持Unknown
		// 假定卡牌身份已知,由外部保证
		// ================================================================

		// 卡密
		[[nodiscard]] auto printed_code(const state::CardInstance& card) const noexcept -> domain::CardCode;
		// 卡牌类型
		[[nodiscard]] auto printed_kind(const state::CardInstance& card) const noexcept -> domain::CardType;
		[[nodiscard]] auto printed_is_kind(const state::CardInstance& card, domain::CardType type) const noexcept -> bool;
		// 卡牌怪兽定义,如果不是怪兽卡返回nullptr
		[[nodiscard]] auto printed_monster_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Monster*;
		// 卡牌印刷属性,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto printed_monster_attribute(const state::CardInstance& card) const noexcept -> std::optional<domain::Attribute>;
		// 卡牌印刷种族,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto printed_monster_race(const state::CardInstance& card) const noexcept -> std::optional<domain::Race>;
		// 卡牌印刷攻击力,如果不是怪兽卡返回null-opt,如果是Unknown返回null-opt
		[[nodiscard]] auto printed_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌印刷守备力,如果不是怪兽卡返回null-opt,如果是Unknown返回null-opt
		[[nodiscard]] auto printed_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌印刷等级,如果不是怪兽卡或者不是有等级怪兽卡返回null-opt
		[[nodiscard]] auto printed_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌印刷阶级,如果不是怪兽卡或者不是有阶级怪兽卡返回null-opt
		[[nodiscard]] auto printed_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌印刷灵摆值,如果不是怪兽卡或者不是灵摆怪兽卡返回null-opt
		[[nodiscard]] auto printed_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>;
		// 卡牌印刷连接箭头,如果不是怪兽卡或者不是连接怪兽卡返回空
		[[nodiscard]] auto printed_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>;
		[[nodiscard]] auto printed_monster_contains_link_marker(const state::CardInstance& card, domain::LinkMarker marker) const noexcept -> bool;
		[[nodiscard]] auto printed_monster_contains_any_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		[[nodiscard]] auto printed_monster_contains_all_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		// 卡牌魔法定义,如果不是魔法卡返回nullptr
		[[nodiscard]] auto printed_spell_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Spell*;
		// 卡牌陷阱定义,如果不是陷阱卡返回nullptr
		[[nodiscard]] auto printed_trap_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Trap*;
		// 卡牌子类型
		[[nodiscard]] auto printed_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>;
		[[nodiscard]] auto printed_contains_subtype(const state::CardInstance& card, domain::CardSubtype subtype) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_any_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_all_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		// 卡牌系列/字段
		[[nodiscard]] auto printed_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&;
		[[nodiscard]] auto printed_contains_archetype(const state::CardInstance& card, dsl::ArchetypeId archetype) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_any_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_all_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		// 卡牌追加卡密
		[[nodiscard]] auto printed_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&;
		[[nodiscard]] auto printed_contains_code(const state::CardInstance& card, domain::CardCode code) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_any_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;
		[[nodiscard]] auto printed_contains_all_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;

		// ================================================================
		// 原本值 -- 一般等于印刷值,但是未知值会被效果修改
		// 假定卡牌身份已知,由外部保证
		// 除了读取数值(攻击力/守备力)的接口,其他和印刷值相同
		// 提供对应的转发接口保持一致性
		// ================================================================

		// 卡密
		[[nodiscard]] auto origin_code(const state::CardInstance& card) const noexcept -> domain::CardCode;
		// 卡牌类型
		[[nodiscard]] auto origin_kind(const state::CardInstance& card) const noexcept -> domain::CardType;
		[[nodiscard]] auto origin_is_kind(const state::CardInstance& card, domain::CardType type) const noexcept -> bool;
		// 卡牌怪兽定义,如果不是怪兽卡返回nullptr
		[[nodiscard]] auto origin_monster_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Monster*;
		// 卡牌原本属性,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_attribute(const state::CardInstance& card) const noexcept -> std::optional<domain::Attribute>;
		// 卡牌原本种族,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_race(const state::CardInstance& card) const noexcept -> std::optional<domain::Race>;
		// 卡牌原本攻击力,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌原本守备力,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌原本等级,如果不是怪兽卡或者不是有等级怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌原本阶级,如果不是怪兽卡或者不是有阶级怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌原本灵摆值,如果不是怪兽卡或者不是灵摆怪兽卡返回null-opt
		[[nodiscard]] auto origin_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>;
		// 卡牌原本连接箭头,如果不是怪兽卡或者不是连接怪兽卡返回空
		[[nodiscard]] auto origin_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>;
		[[nodiscard]] auto origin_monster_contains_link_marker(const state::CardInstance& card, domain::LinkMarker marker) const noexcept -> bool;
		[[nodiscard]] auto origin_monster_contains_any_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		[[nodiscard]] auto origin_monster_contains_all_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		// 卡牌魔法定义,如果不是魔法卡返回nullptr
		[[nodiscard]] auto origin_spell_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Spell*;
		// 卡牌陷阱定义,如果不是陷阱卡返回nullptr
		[[nodiscard]] auto origin_trap_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Trap*;
		// 卡牌子类型
		[[nodiscard]] auto origin_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>;
		[[nodiscard]] auto origin_contains_subtype(const state::CardInstance& card, domain::CardSubtype subtype) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_any_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_all_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		// 卡牌系列/字段
		[[nodiscard]] auto origin_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&;
		[[nodiscard]] auto origin_contains_archetype(const state::CardInstance& card, dsl::ArchetypeId archetype) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_any_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_all_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		// 卡牌追加卡密
		[[nodiscard]] auto origin_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&;
		[[nodiscard]] auto origin_contains_code(const state::CardInstance& card, domain::CardCode code) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_any_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;
		[[nodiscard]] auto origin_contains_all_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;

		// ================================================================
		// 效果值/当前值 -- 原本值 + 静态与持续修饰
		// 假定卡牌身份已知,由外部保证
		// ================================================================

		// 卡密
		[[nodiscard]] auto effective_code(const state::CardInstance& card) const noexcept -> domain::CardCode;
		// 卡牌类型
		[[nodiscard]] auto effective_kind(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardType>;
		[[nodiscard]] auto effective_contains_kind(const state::CardInstance& card, domain::CardType type) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_any_kind(const state::CardInstance& card, utility::EnumMask<domain::CardType> types) const noexcept -> bool;
		// 卡牌当前属性,如果不是怪兽卡返回空
		[[nodiscard]] auto effective_monster_attribute(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Attribute>;
		[[nodiscard]] auto effective_monster_contains_attribute(const state::CardInstance& card, domain::Attribute attribute) const noexcept -> bool;
		// 卡牌当前种族,如果不是怪兽卡返回空
		[[nodiscard]] auto effective_monster_race(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Race>;
		// 卡牌当前攻击力,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto effective_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌当前守备力,如果不是怪兽卡返回null-opt
		[[nodiscard]] auto effective_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>;
		// 卡牌当前等级,如果不是怪兽卡或者不是有等级怪兽卡返回null-opt
		[[nodiscard]] auto effective_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌当前阶级,如果不是怪兽卡或者不是有阶级怪兽卡返回null-opt
		[[nodiscard]] auto effective_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>;
		// 卡牌原本灵摆值,如果不是怪兽卡或者不是灵摆怪兽卡返回null-opt
		[[nodiscard]] auto effective_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>;
		// 卡牌原本连接箭头,如果不是怪兽卡或者不是连接怪兽卡返回空
		[[nodiscard]] auto effective_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>;
		[[nodiscard]] auto effective_monster_contains_link_marker(const state::CardInstance& card, domain::LinkMarker marker) const noexcept -> bool;
		[[nodiscard]] auto effective_monster_contains_any_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		[[nodiscard]] auto effective_monster_contains_all_link_markers(const state::CardInstance& card, utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool;
		// 卡牌子类型
		[[nodiscard]] auto effective_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>;
		[[nodiscard]] auto effective_contains_subtype(const state::CardInstance& card, domain::CardSubtype subtype) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_any_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_all_subtypes(const state::CardInstance& card, utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool;
		// 卡牌系列/字段
		[[nodiscard]] auto effective_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&;
		[[nodiscard]] auto effective_contains_archetype(const state::CardInstance& card, dsl::ArchetypeId archetype) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_any_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_all_archetypes(const state::CardInstance& card, std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool;
		// 卡牌追加卡密
		[[nodiscard]] auto effective_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&;
		[[nodiscard]] auto effective_contains_code(const state::CardInstance& card, domain::CardCode code) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_any_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;
		[[nodiscard]] auto effective_contains_all_codes(const state::CardInstance& card, std::span<const domain::CardCode> codes) const noexcept -> bool;

		// ================================================================
		// 效果赋予能力
		// ================================================================

		// 获取防护能力
		[[nodiscard]] auto effective_protections(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Protection>;
		// 检查是否包含指定防护
		[[nodiscard]] auto effective_contains_protection(const state::CardInstance& card, domain::Protection protection) const noexcept -> bool;
		// 检查是否包含任意指定防护
		[[nodiscard]] auto effective_contains_any_protections(const state::CardInstance& card, utility::EnumMask<domain::Protection> protections) const noexcept -> bool;
		// 检查是否包含所有指定防护
		[[nodiscard]] auto effective_contains_all_protections(const state::CardInstance& card, utility::EnumMask<domain::Protection> protections) const noexcept -> bool;

		// 能否直接攻击(不要求对方场上没有怪兽)
		[[nodiscard]] auto can_attack_directly(const state::CardInstance& card) const noexcept -> bool;

		// 按召唤玩家求值这张怪兽的召唤许可,包括在对方回合进行的召唤
		// TODO: 移动到合适的地方,或者优化设计
		[[nodiscard]] auto normal_summon_requirements(domain::Player player, state::reference_slot_type card) const noexcept -> NormalSummonRequirementList;
	};
}
