#pragma once

#include <span>
#include <variant>

#include <cg/utility/variant.hpp>

#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/slot.hpp>

#include <cg/dsl/effect_ref.hpp>

#include <cg/execution/attack_choice.hpp>
#include <cg/execution/effect_source.hpp>
#include <cg/execution/event.hpp>
#include <cg/execution/value.hpp>
#include <cg/execution/summon/synchro.hpp>
#include <cg/execution/summon/xyz_procedure_choice.hpp>
#include <cg/execution/summon/xyz.hpp>
#include <cg/execution/summon/link.hpp>

namespace cg::execution
{
	// 所有问题都借用规则调用方的候选,有效期到本次答复或本局关闭为止

	// ==========================================================================================================
	// 触发效果
	// ==========================================================================================================

	// 一个可选择的触发效果
	class TriggerChoice
	{
	public:
		// 控制者
		domain::Player controller;
		// 效果来源
		EffectSource source;
		// 触发事件快照(触发源 + 事件关联卡)
		EventWindow window;
		// 选发/必发
		bool optional;
	};

	// 当前需要外部驱动决策的一组触发(SEGOC的同一优先级组)
	class TriggerOrderDecision
	{
	public:
		using candidates_type = std::span<const TriggerChoice>;

		// 需要做出选择的玩家
		domain::Player player;
		// true = 选发组(可选子集);false = 必发组(必须全选,仅决定顺序)
		bool optional;
		// 候选;驱动返回的索引指向此列表,顺序即发动顺序
		candidates_type candidates;
	};

	// ==========================================================================================================
	// 连锁
	// ==========================================================================================================

	// 一个可以追加到连锁上的候选效果
	class ChainResponseChoice
	{
	public:
		// 效果来源卡
		state::reference_slot_type source;
		// 效果引用
		dsl::EffectRef effect;
		// 该效果的咒文速度
		domain::EffectSpeed speed;
	};

	// 连锁窗口:持有优先权的玩家可以追加一环,也可以放过
	class ChainResponseDecision
	{
	public:
		using candidates_type = std::span<const ChainResponseChoice>;

		// FIXME: 定义在合适的位置
		using size_type = std::uint16_t;
		constexpr static size_type max_length = 64;

		// 持有优先权的玩家
		domain::Player player;
		// 当前已成立的环数(0 = 还没有任何环)
		size_type length;
		// 新环必须达到的速度下限(已有环时为最后一环的速度;否则NONE)
		domain::EffectSpeed speed;
		// 当前时点或合法候选命中提示,已有连锁可直接由length判断
		bool has_hint;
		// 候选;驱动返回的下标指向此列表,返回空 = 放过
		candidates_type candidates;
	};

	// ==========================================================================================================
	// 攻击
	// ==========================================================================================================

	class AttackMonster
	{
	public:
		state::reference_slot_type target;
	};

	class AttackReplayDecision
	{
	public:
		using choice_type = AttackChoice<AttackMonster>;

		using candidates_type = std::span<const choice_type>;

		domain::Player player;
		state::reference_slot_type attacker;
		candidates_type candidates;
	};

	// ==========================================================================================================
	// 选卡
	// ==========================================================================================================

	// 由发起选择的规则指定,筛选后的候选所在区域不足以判断可见范围
	enum class CardSelectionKind : std::uint8_t
	{
		ORDINARY,
		OWN_DECK_SEARCH,
		OWN_HAND_OR_DECK,
		OWN_EXTRA_DECK,
	};

	// 候选由求值方持有,正式待答只借用其中的实例
	class CardSelectionOptions
	{
	public:
		Group::size_type min;
		Group::size_type max;
		Group candidates;
	};

	class CardSelectionDecision
	{
	public:
		using candidates_type = std::span<const state::reference_slot_type>;
		using size_type = candidates_type::size_type;

		domain::Player player;
		CardSelectionKind kind;
		size_type min;
		size_type max;
		candidates_type candidates;

		[[nodiscard]] constexpr auto allows_deck_search() const noexcept -> bool
		{
			return kind == CardSelectionKind::OWN_DECK_SEARCH || kind == CardSelectionKind::OWN_HAND_OR_DECK;
		}
	};

	// 从指定宿主当前完整素材序列中选择一张
	class OverlaySelectionDecision
	{
	public:
		using candidates_type = std::span<const state::reference_slot_type>;

		domain::Player player;
		state::reference_slot_type host;
		candidates_type candidates;
	};

	// ==========================================================================================================
	// 选择区域和表示形式
	// ==========================================================================================================

	class MonsterLocationDecision
	{
	public:
		using candidates_type = std::span<const domain::AnyMonsterLocation>;

		domain::Player player;
		Card card;
		candidates_type candidates;
	};

	class SpellTrapLocationDecision
	{
	public:
		using candidates_type = std::span<const domain::SpellTrapLocation>;

		domain::Player player;
		state::reference_slot_type card;
		candidates_type candidates;
	};

	class MonsterPositionDecision
	{
	public:
		using candidates_type = std::span<const domain::Position>;

		domain::Player player;
		Card card;
		candidates_type candidates;
	};

	// 选额外怪兽后冻结该实例和本次选材约束,只接受完整素材组
	class SynchroMaterialDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		std::reference_wrapper<const SynchroSelection> selection;
	};

	class LinkMaterialDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		std::reference_wrapper<const LinkSelection> selection;
	};

	class XyzProcedureDecision
	{
	public:
		using candidates_type = std::span<const XyzProcedureChoice>;

		domain::Player player;
		state::reference_slot_type card;
		candidates_type candidates;
	};

	class XyzMaterialDecision
	{
	public:
		domain::Player player;
		state::reference_slot_type card;
		dsl::SummonProcedureRef route;
		std::reference_wrapper<const XyzSelection> selection;
	};

	// ==========================================================================================================
	// 玩家决策
	// ==========================================================================================================

	class Decision : public std::variant<
				TriggerOrderDecision,
				ChainResponseDecision,
				AttackReplayDecision,
				CardSelectionDecision,
				OverlaySelectionDecision,
				MonsterLocationDecision,
				SpellTrapLocationDecision,
				MonsterPositionDecision,
				SynchroMaterialDecision,
				LinkMaterialDecision,
				XyzProcedureDecision,
				XyzMaterialDecision
			>
	{
	public:
		using variant::variant;

		enum class Kind : std::uint8_t
		{
			TRIGGER_ORDER = utility::variant_index_v<TriggerOrderDecision, Decision>,
			CHAIN_RESPONSE = utility::variant_index_v<ChainResponseDecision, Decision>,
			ATTACK_REPLAY = utility::variant_index_v<AttackReplayDecision, Decision>,
			CARD_SELECTION = utility::variant_index_v<CardSelectionDecision, Decision>,
			OVERLAY_SELECTION = utility::variant_index_v<OverlaySelectionDecision, Decision>,
			MONSTER_LOCATION = utility::variant_index_v<MonsterLocationDecision, Decision>,
			SPELL_TRAP_LOCATION = utility::variant_index_v<SpellTrapLocationDecision, Decision>,
			MONSTER_POSITION = utility::variant_index_v<MonsterPositionDecision, Decision>,
			SYNCHRO_MATERIAL = utility::variant_index_v<SynchroMaterialDecision, Decision>,
			LINK_MATERIAL = utility::variant_index_v<LinkMaterialDecision, Decision>,
			XYZ_PROCEDURE = utility::variant_index_v<XyzProcedureDecision, Decision>,
			XYZ_MATERIAL = utility::variant_index_v<XyzMaterialDecision, Decision>,
		};

		[[nodiscard]] constexpr auto kind() const noexcept -> Kind
		{
			return static_cast<Kind>(index());
		}

		[[nodiscard]] constexpr auto player() const noexcept -> domain::Player
		{
			return std::visit(
				[](const auto& question) noexcept -> domain::Player
				{
					return question.player;
				},
				*this
			);
		}
	};
}
