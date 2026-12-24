#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>

#include <cg/dsl/effect_ref.hpp>
#include <cg/dsl/special_summon.hpp>
#include <cg/dsl/trigger.hpp>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>

namespace cg::dsl
{
	// ==================================================================================================================================================================================
	// 定义
	// ==================================================================================================================================================================================

	// ===========================================
	// 激活窗口
	// ===========================================

	// 卡自身的发动(魔法/陷阱)
	class CardActivation
	{
	public:
		// 事件型发动时点(可选);空 = 开放状态/连锁响应
		std::optional<TriggerSpec> timing;
		// 发动时所处阶段,空集合表示不另作限制
		utility::EnumMask<domain::Phase> phases;

		[[nodiscard]] auto operator==(const CardActivation&) const -> bool = default;
	};

	// 启动効果
	class Ignition
	{
	public:
		[[nodiscard]] auto operator==(const Ignition&) const -> bool = default;
	};

	// 诱发效果(事件/期间触发;含flip等子类)
	class Trigger
	{
	public:
		TriggerSpec spec;
		// true = 任意 / false = 必发
		bool optional;

		[[nodiscard]] auto operator==(const Trigger&) const -> bool = default;
	};

	// 诱发即时效果
	// 可发动窗口 = 快效果时点系统
	class Quick
	{
	public:
		utility::EnumMask<domain::Phase> phases;
		std::optional<domain::RelativePlayer> turn_player;

		[[nodiscard]] auto operator==(const Quick&) const -> bool = default;
	};

	class ActivationKind : public std::variant<CardActivation, Ignition, Trigger, Quick>
	{
	public:
		using variant::variant;
	};

	// ===========================================
	// 使用次数限制
	// ===========================================

	enum class UsageKind : std::uint8_t
	{
		// 一回合一次(实例+效果,使用过后如果控制权发生转移,对方不可以使用,切换回合重置)
		TURN_PER_CARD,
		// 卡名一回合一次(卡密+玩家+效果,使用过后如果控制权发生转移,对方可以使用,切换回合重置)
		TURN_PER_NAME,
		// 本条连锁内的同一来源关联与效果,只查已成立的链环
		CHAIN_PER_CARD,
		// 同一卡实例只能使用1次(实例+效果,跨区失去关联或翻里侧时重置,控制权转移和切换回合不重置)
		ONCE_PER_CARD,
		// 决斗一次(卡密+玩家+效果,使用过后如果控制权发生转移,对方可以使用,且切换回合不重置)
		ONCE_PER_DUEL,
	};

	enum class RestrictionVerb : std::uint8_t
	{
		// 「use」: 使用,发动被无效也当使用过
		USE,
		// 「activate」: 发动,发动被无效当没有发动过
		ACTIVATE,
		// 「apply」: 适用,效果被无效或者被改动当没有发动过
		APPLY,
	};

	class UsageRestriction
	{
	public:
		// 要么没有限制,有限制也不会超过255次(同时可以减少填充)
		using size_type = std::uint8_t;

		// 使用限制维度;可多选,如 [TURN_PER_NAME, ONCE_PER_CARD]
		utility::EnumMask<UsageKind> kind;
		size_type count;
		RestrictionVerb verb;

		// 只有这些维度写入决斗状态,同链次数随链本身结束
		[[nodiscard]] constexpr auto persistent_kinds() const noexcept -> utility::EnumMask<UsageKind>
		{
			return kind.subtract(utility::EnumMask{UsageKind::CHAIN_PER_CARD});
		}

		[[nodiscard]] auto operator==(const UsageRestriction&) const -> bool = default;
	};

	// ===========================================
	// 效果属性(伤害步骤可发动性等)
	// ===========================================

	enum class EffectProperty : std::uint8_t
	{
		// 卡片文本明确允许在伤害步骤发动(具体窗口由脚本的时点负责)
		DAMAGE_STEP,
		// 在伤害计算时发动(仅 PERFORM_CALCULATION 窗口)
		DAMAGE_CALCULATION,
		// 直接改变怪兽的攻击力/守备力(仅 START / BEFORE_CALCULATION 窗口)
		ATK_DEF_CHANGE,
		// 无效卡片/效果的发动(伤害步骤内任意窗口)
		ACTIVATION_NEGATE,
		// 本次发动不能被无效;不限制对方连锁或无效效果
		CANNOT_NEGATE_ACTIVATION,
		// 本次效果不能被无效;与发动保护分别判定
		CANNOT_NEGATE_EFFECT,
	};

	// ===========================================
	// 发动类效果
	// ===========================================

	// 自由响应的额外提示
	// 方向相对效果控制者,省略时双方都匹配
	class HintTiming
	{
	public:
		TriggerSource source;
		utility::EnumMask<domain::RelativePlayer> sides;

		[[nodiscard]] auto operator==(const HintTiming&) const -> bool = default;
	};

	class HintTimingList : public std::vector<HintTiming>
	{
	public:
		using vector::vector;
	};

	class ActivatedEffect
	{
	public:
		// 激活窗口
		ActivationKind activation;
		// 可发动所在区域
		utility::EnumMask<domain::Zone> activation_zones;
		// 发动条件(冒号前;仅发动时需满足)
		std::optional<Expression> condition;
		// 代价(分号前;发动时)
		StatementList cost;
		// 取对象(分号前;发动时)
		StatementList target;
		// 效果处理(结算时)
		StatementList effect;
		// 任一项命中即提示,不参与发动判定
		HintTimingList hint_timing;

		[[nodiscard]] auto operator==(const ActivatedEffect&) const -> bool = default;

		// 未声明发动区域的起动效果默认只在场上发动,墓地必须显式声明
		[[nodiscard]] constexpr auto is_graveyard_ignition() const noexcept -> bool
		{
			return std::holds_alternative<Ignition>(activation) && activation_zones.contains(domain::Zone::GRAVEYARD);
		}
	};

	// ===========================================
	// 持续类效果
	// ===========================================

	// 静态修饰符(static 类原语调用)
	class StaticModifier
	{
	public:
		Primitive primitive;
		// 位置参数
		ExpressionList args;

		[[nodiscard]] auto operator==(const StaticModifier&) const -> bool = default;
	};

	class StaticModifierList : public std::vector<StaticModifier>
	{
	public:
		using vector::vector;
	};

	class StaticEffect
	{
	public:
		// 默认来源区域:场上四区
		constexpr static utility::EnumMask<domain::Zone> default_zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		// 来源区域
		utility::EnumMask<domain::Zone> zones;
		// 适用对象(作用域表达式:对候选卡的谓词)
		ScopedExpression apply_to;
		// 生效条件
		std::optional<Expression> condition;
		// 修饰符列表
		StaticModifierList modifiers;

		[[nodiscard]] auto operator==(const StaticEffect&) const -> bool = default;
	};

	// ===========================================
	// 效果特招(不发动、不入连锁,但仍属于效果)
	// ===========================================

	// 与 RuleSpecialProcedure 的区别:
	// - RuleSpecialProcedure 是效果外文本/召唤条件,不是效果;
	// - UnclassifiedSpecialSummon 是效果,受 Effect 级别的 usage / 效果无效等规则影响
	// 需要发动的效果特招不使用本类型:使用 ActivatedEffect + effect 中的 special_summon
	class UnclassifiedSpecialSummon
	{
	public:
		SpecialSummonSpec spec;

		[[nodiscard]] constexpr auto operator==(const UnclassifiedSpecialSummon&) const -> bool = default;
	};

	// ===========================================
	// 通常召唤要求的放宽(不发动、不入连锁,但仍属于效果)
	// ===========================================

	// 与"按原本等级算祭品"的规则基线并列:这是效果给出来的另一种合法要求
	// - 例:时械神「自己场上没有怪兽存在的场合,这张卡可以不作解放地召唤」→ tributes = 0
	// - 例:允许把对方场上的怪兽解放来作祭品 → sources 含 OPPONENT_FIELD
	class NormalSummonPermission
	{
	public:
		// 发动条件(冒号前;仅发动时需满足)
		std::optional<Expression> condition;
		// 覆盖祭品数;空 = 保持按原本等级算的基线
		std::optional<std::uint8_t> tributes;
		// 在基线(自己场上)之外追加可用的祭品来源
		utility::EnumMask<domain::SummonMaterialSource> sources;

		[[nodiscard]] constexpr auto operator==(const NormalSummonPermission&) const -> bool = default;
	};

	// ===========================================
	// 效果(稳定标识 + 定义体)
	// ===========================================

	class EffectBody : public std::variant<ActivatedEffect, StaticEffect, UnclassifiedSpecialSummon, NormalSummonPermission>
	{
	public:
		using variant::variant;
	};

	class Effect
	{
	public:
		// 该效果是第几个效果
		EffectRef::index_type index;
		// 效果定义体
		EffectBody body;
		// 使用次数限制(可选;没有 = 无限制)
		std::optional<UsageRestriction> usage;
		// 该效果与哪些效果互斥(按卡名、按回合)
		std::optional<EffectRef::index_type> mutex_indices;
		// 效果属性(伤害步骤可发动性等)
		utility::EnumMask<EffectProperty> properties;

		[[nodiscard]] auto operator==(const Effect&) const -> bool = default;
	};

	class EffectList : public std::vector<Effect>
	{
	public:
		using vector::vector;
	};

	// ==================================================================================================================================================================================
	// 常量
	// ==================================================================================================================================================================================

	// ==================================================================================================================================================================================
	// 函数
	// ==================================================================================================================================================================================

	// ===========================================
	// 效果维度
	// ===========================================

	// 该使用维度是否按回合清空
	[[nodiscard]] constexpr auto is_turn_scoped(const UsageKind kind) noexcept -> bool
	{
		return kind == UsageKind::TURN_PER_CARD || kind == UsageKind::TURN_PER_NAME;
	}

	// 该使用维度是否按"卡密 + 玩家"计数(而不是按实例)
	// - 实例维度:控制权转移不重置,换人也不能用
	// - 卡名维度:控制权转移后对方可以用
	[[nodiscard]] constexpr auto is_name_scoped(const UsageKind kind) noexcept -> bool
	{
		return kind == UsageKind::TURN_PER_NAME || kind == UsageKind::ONCE_PER_DUEL;
	}

	// ===========================================
	// 咒文速度
	// ===========================================

	// 由卡类型/子类型与激活窗口推导:
	// - `CardActivation` = 卡自身的发动(魔法/陷阱),速度由卡类型决定;
	// - `Ignition` / `Trigger` = 1,`Quick` = 2
	[[nodiscard]] constexpr auto speed_of(const domain::CardType type, const utility::EnumMask<domain::CardSubtype> subtypes, const ActivationKind& activation) noexcept -> domain::EffectSpeed
	{
		return std::visit(
			utility::Overloaded
			{
					[&]([[maybe_unused]] const CardActivation& kind) noexcept -> domain::EffectSpeed
					{
						switch (type)
						{
							case domain::CardType::MONSTER:
							{
								// 怪兽不使用卡自身的"发动"
								// 怪兽效果见Ignition/Trigger/Quick
								return domain::EffectSpeed::NONE;
							}
							case domain::CardType::SPELL:
							{
								if (subtypes.contains(domain::CardSubtype::QUICK_PLAY))
								{
									return domain::EffectSpeed::QUICK;
								}

								return domain::EffectSpeed::NORMAL;
							}
							case domain::CardType::TRAP:
							{
								if (subtypes.contains(domain::CardSubtype::COUNTER))
								{
									return domain::EffectSpeed::COUNTER;
								}

								return domain::EffectSpeed::QUICK;
							}
							default: // NOLINT(clang-diagnostic-covered-switch-default)
							{
								std::unreachable();
							}
						}
					},
					[]([[maybe_unused]] const Ignition& kind) noexcept -> domain::EffectSpeed
					{
						return domain::EffectSpeed::NORMAL;
					},
					[]([[maybe_unused]] const Trigger& kind) noexcept -> domain::EffectSpeed
					{
						return domain::EffectSpeed::NORMAL;
					},
					[]([[maybe_unused]] const Quick& kind) noexcept -> domain::EffectSpeed
					{
						return domain::EffectSpeed::QUICK;
					},
			},
			activation
		);
	}
}
