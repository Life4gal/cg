#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/reason.hpp>
#include <cg/domain/summon.hpp>

#include <cg/state/slot.hpp>

#include <cg/dsl/effect.hpp>
#include <cg/dsl/state.hpp>
#include <cg/dsl/effect_ref.hpp>

namespace cg::state
{
	enum class PermanentFlag : std::uint8_t
	{
		// 是否是衍生物
		TOKEN,
		// 是否曾经完成正规召唤
		PROPERLY_SUMMONED,
	};

	enum class TurnFlag : std::uint8_t
	{
		// 本回合出场过(召唤/盖放/特招)
		SUMMONED,
		// 本回合已反转召唤
		// 反转包含反转召唤,且只有`玩家在自己主要阶段主动进行的、将怪兽从里侧守备表示转为表侧攻击表示的反转行为`才算反转召唤
		FLIP_SUMMONED,
		// 本回合被反转/翻面(里侧→表侧;不分来源)
		FLIPPED,
		// 本回合已变更表示形式
		POSITION_CHANGED,
		// 本回合已宣言攻击
		ATTACKED,
		// 本回合不能攻击(效果影响)
		CANNOT_ATTACK,
	};

	// 是否仍关联与当前区域、表示形式等条件分别判断
	class CardRelation
	{
	public:
		using generation_type = std::uint32_t;

	private:
		reference_slot_type card_;
		generation_type generation_;

	public:
		explicit CardRelation(reference_slot_type card) noexcept;

		[[nodiscard]] auto card() const noexcept -> reference_slot_type;

		[[nodiscard]] auto related() const noexcept -> bool;
	};

	class MoveProvenance
	{
	public:
		// 移动前的控制者
		domain::Player controller;
		// 移动原因
		utility::EnumMask<domain::Reason> reason;
		// 移动发生的回合
		domain::TurnId turn_id;
		// 移动前位置
		domain::Placement placement;
		// 导致移动的效果(卡密 + 脚本内下标);非效果导致的移动为空
		std::optional<dsl::EffectRef> effect;

		[[nodiscard]] constexpr auto operator==(const MoveProvenance& other) const noexcept -> bool = default;
	};

	class SummonRecord
	{
	public:
		// 当前控制者
		domain::Player controller;
		// 召唤方式
		domain::SummonMethod method;
		// 召唤发生的回合
		domain::TurnId turn_id;
		// 召唤前的位置
		domain::Placement from;
		// 召唤成立时直接使用的素材(如果是叠放超量召唤,例如无限叠放在新星上时只记录新星)
		reference_slots_type materials;
	};

	class ScriptStatePerCard
	{
	public:
		// 脚本私有状态:键 + 寿命 + 载荷
		// - 寿命由声明决定,随条目一起存:清点时不依赖content层的注册表,快照也自包含
		// - 载荷要么是整数值(标记/计数/投币结果),要么是"关于哪张卡"(实例引用)

		// execution::Integer::value_type
		using value_type = std::int64_t;
		using payload_type = std::variant<value_type, reference_slot_type>;

		dsl::StateKey key;
		dsl::StateLifetime lifetime;

		payload_type payload;
	};

	class ScriptStatePerCardList : public std::vector<ScriptStatePerCard>
	{
	public:
		using vector::vector;
	};

	class EffectUse
	{
	public:
		// =======================
		// dsl::EffectRef
		// =======================

		// dsl::EffectRef::code == CardState::code
		// 效果在脚本内的下标
		// 本来可以不保存下标(CardState::effect_uses的索引即为下标),但是卡牌实例创建时不绑定身份,也就不知道卡牌效果
		// 所以目前CardState::effect_uses的元素顺序为记录顺序
		dsl::EffectRef::index_type effect;

		// =======================
		// dsl::UsageRestriction
		// =======================

		// 限制维度(多个维度记录多个使用记录)
		dsl::UsageKind kind;
		// 已使用次数(TURN_* 维度在回合切换时清空;ONCE_* 维度不清)
		dsl::UsageRestriction::size_type count;

		// 使用时的控制者(卡名/决斗维度按玩家算;实例维度不读它)
		domain::Player user;
		// ONCE_PER_CARD 中尚待确认的次数,随本条记录一起失效
		dsl::UsageRestriction::size_type pending;
	};

	class EffectUseList : public std::vector<EffectUse>
	{
	public:
		using vector::vector;
	};

	// 卡牌数据
	class CardState
	{
	public:
		// 卡密;空 = 该视角下不可知(里侧卡)
		std::optional<domain::CardCode> code;

		// 拥有者
		domain::Player owner;
		// 控制者
		domain::Player controller;
		// 当前位置
		domain::Placement placement;

		// 持续的状态标记
		utility::EnumMask<PermanentFlag> permanent_flags;
		// 本回合的状态标记
		utility::EnumMask<TurnFlag> turn_flags;

		// 当前附属的全部素材,包括从原宿主承接的素材,按叠放顺序保存
		// 每张附属卡只出现在一个宿主的列表中,转移归属时保留原有的召唤记录
		reference_slots_type overlays;

		// 跨区域后即使回到原位置也不能恢复旧关联,翻面和同类场区内移动保留关联
		CardRelation::generation_type generation;

		// 最近一次移动前的快照
		MoveProvenance move_provenance;
		// 最近一次召唤的记录
		SummonRecord summon_record;
		// 脚本私有状态
		ScriptStatePerCardList script_states;
		// 各效果的使用记录
		EffectUseList effect_uses;
	};

	class Modify;

	// 卡牌实例:不可复制的身份锚点 + 卡牌数据的只读视图
	class CardInstance
	{
		friend Modify;

		CardState state_;

		// 可写视图:仅 Modify 可见
		[[nodiscard]] auto state() noexcept -> CardState&;

	public:
		explicit CardInstance(domain::Player owner, std::optional<domain::CardCode> code = std::nullopt) noexcept;

		CardInstance(const CardInstance&) noexcept = delete;
		auto operator=(CardInstance&) noexcept -> CardInstance& = delete;
		CardInstance(CardInstance&&) noexcept = default;
		auto operator=(CardInstance&&) noexcept -> CardInstance& = delete;

		~CardInstance() noexcept = default;

		// ================================================================
		// 只读视图
		// ================================================================

		[[nodiscard]] auto state() const noexcept -> const CardState&;

		// ================================================================
		// 卡密
		// ================================================================

		// 该视角下是否知道卡密(里侧卡为false)
		[[nodiscard]] auto has_code() const noexcept -> bool;

		// 卡密;不可知时为空
		[[nodiscard]] auto code() const noexcept -> std::optional<domain::CardCode>;

		// ================================================================
		// 实例信息
		// ================================================================

		// 卡牌拥有者
		[[nodiscard]] auto owner() const noexcept -> domain::Player;

		// 卡牌控制者
		[[nodiscard]] auto controller() const noexcept -> domain::Player;

		// 卡牌当前位置
		[[nodiscard]] auto placement() const noexcept -> const domain::Placement&;

		// ================================================================
		// 运行时状态
		// ================================================================

		// 卡牌当前持有的超量素材
		[[nodiscard]] auto overlays() const noexcept -> const reference_slots_type&;

		// =====================
		// 持续的状态标记
		// =====================

		[[nodiscard]] auto permanent_flags() const noexcept -> utility::EnumMask<PermanentFlag>;

		// 是否为衍生物
		[[nodiscard]] auto is_token() const noexcept -> bool;

		// 是否曾经完成正规召唤
		[[nodiscard]] auto properly_summoned() const noexcept -> bool;

		// =====================
		// 本回合的状态标记
		// =====================

		[[nodiscard]] auto turn_flags() const noexcept -> utility::EnumMask<TurnFlag>;

		// 本回合是否出场过
		[[nodiscard]] auto summoned() const noexcept -> bool;

		// 本回合反转召唤过
		[[nodiscard]] auto flip_summoned() const noexcept -> bool;

		// 本回合被翻面过(里侧 → 表侧;不分来源)
		[[nodiscard]] auto flipped() const noexcept -> bool;

		// 本回合变更表示形式过
		[[nodiscard]] auto position_changed() const noexcept -> bool;

		// 本回合是否已经宣言攻击
		[[nodiscard]] auto has_attacked() const noexcept -> bool;

		// 本回合是否不能攻击
		[[nodiscard]] auto cannot_attack() const noexcept -> bool;

		// =====================
		// 移动快照
		// =====================

		// 最近一次移动前的快照
		[[nodiscard]] auto move_provenance() const noexcept -> const MoveProvenance&;

		// =====================
		// 召唤记录
		// =====================

		// 最近一次召唤的记录
		[[nodiscard]] auto summon_record() const noexcept -> const SummonRecord&;

		// =====================
		// 脚本私有状态
		// =====================

		// 当前实例绑定的脚本私有状态
		[[nodiscard]] auto script_states() const noexcept -> const ScriptStatePerCardList&;

		// =====================
		// 效果使用记录
		// =====================

		// 当前效果的使用记录
		[[nodiscard]] auto effect_uses() const noexcept -> const EffectUseList&;
	};
}
