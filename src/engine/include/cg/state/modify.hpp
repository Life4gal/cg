#pragma once

#include <cg/state/state.hpp>

namespace cg::state
{
	class Modify
	{
	public:
		using size_type = Field::size_type;

	private:
		std::reference_wrapper<State> state_;

		[[nodiscard]] auto get_data() noexcept -> State::ModifyData;
		[[nodiscard]] auto get_card_state(CardInstance& card) noexcept -> CardState&;

	public:
		explicit Modify(State& state) noexcept;

		// 仅测试用
		auto test_set_hidden_data(const HiddenData& new_hidden_data) noexcept -> void;

		// ==================================================================================
		// 卡牌实例访问
		// ==================================================================================

		// 取得可写引用
		// FIXME: 公开吗?
		[[nodiscard]] auto acquire(reference_slot_type card) noexcept -> CardInstance&;

		// =========================================================================================================
		// 状态
		// =========================================================================================================

		// 设置当前回合ID
		auto set_turn_id(domain::TurnId new_turn_id) noexcept -> void;

		// 整体覆盖实例和场地以外的状态(快照恢复)
		auto restore(
			domain::TurnId new_turn_id,
			const HiddenData& new_hidden_data,
			std::array<ScriptStatePerPlayerList, 2> new_player_states,
			LingeringModifierList new_lingering_modifiers,
			State::summon_limits_type new_summon_limits
		) noexcept -> void;

		// =========================================================================================================
		// 场地
		// =========================================================================================================

		// 设置指定玩家的生命值
		auto set_life_points(domain::Player player, std::underlying_type_t<domain::AttackDefense> value) noexcept -> void;
		// 改变指定玩家的生命值
		auto change_life_points(domain::Player player, std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void;

		// 切洗指定玩家的卡组
		auto shuffle_deck(domain::Player player, std::mt19937_64& random) noexcept -> void;

		// 从指定玩家的卡组抽取指定数量的卡牌
		// 不提供可能失败的接口,必须先从Query获取,然后检查,最后抽牌
		// [[nodiscard]] auto draw_cards(domain::Player player, size_type count) noexcept -> PeekDeckResult;

		// 从指定玩家的卡组抽取指定数量(PeekDeckResult::requested)的卡牌
		[[nodiscard]] auto draw_cards(const PeekDeckResult& peek_result) noexcept -> reference_slots_type;

		// 从指定玩家的卡组抽取可用数量(PeekDeckResult::cards.size())的卡牌
		[[nodiscard]] auto draw_available_cards(const PeekDeckResult& peek_result) noexcept -> reference_slots_type;

		// =======================
		// 脚本状态(玩家级)
		// =======================

	private:
		auto set_player_state(domain::Player player, const ScriptStatePerPlayer& state) noexcept -> void;

	public:
		// 设置玩家级脚本状态(载荷只有整数)
		auto set_player_state(domain::Player player, dsl::StateKey key, dsl::StateLifetime lifetime, ScriptStatePerPlayer::value_type value) noexcept -> void;
		// 手动清除一个键
		auto clear_player_state(domain::Player player, dsl::StateKey key) noexcept -> void;

		// 按寿命清点脚本状态(玩家级+所有实例;回合结束/连锁结束一类由流程层调用)
		auto clear_states(dsl::StateLifetime lifetime) noexcept -> void;

		// =======================
		// 持续修饰
		// =======================

		// 添加持续修饰
		auto add_lingering_modifier(LingeringModifier modifier) noexcept -> void;

		// 按寿命清点持续修饰
		auto clear_lingerings(dsl::StateLifetime lifetime) noexcept -> void;

		auto record_summon_procedure(domain::Player player, domain::CardCode code) noexcept -> void;

		// ==================================================================================
		// 卡牌实例位置变换
		// ==================================================================================

	private:
		// 写入位置并按规则维护派生标记(表侧周期、正规召唤、禁攻)
		auto apply_placement(CardInstance& card, domain::Placement placement) noexcept -> void;

	public:
		template<typename P>
			requires(
				// Placement子类型
				utility::variant_index_v<P, domain::Placement> != utility::invalid_variant_index ||
				// AnyFieldPlacement
				std::is_same_v<P, domain::AnyFieldPlacement> ||
				// AnyMonsterPlacement
				std::is_same_v<P, domain::AnyMonsterPlacement>
			)
		auto place(CardInstance& card, const domain::Player controller, const P placement) noexcept -> optional_slot_type
		{
			if constexpr (utility::variant_index_v<P, domain::Placement> != utility::invalid_variant_index)
			{
				return this->place(card, controller, domain::Placement{placement});
			}
			else
			{
				return this->place(card, controller, domain::placement_of(placement));
			}
		}

		// 将卡牌实例放置到指定控制者的指定位置(自动从原位置移除)
		// 返回被覆盖的卡牌实例(袋区不会覆盖,总是nullptr)
		auto place(CardInstance& card, domain::Player controller, domain::Placement placement) noexcept -> optional_slot_type;

		// 将卡牌实例放置到指定控制者的指定位置(自动从原位置移除)(袋区只有手牌区允许控制者不为所有者)
		auto place(CardInstance& card, domain::Player controller, domain::AnyBagPlacement placement, domain::ReturnDeckPlacement rdp) noexcept -> void;

		template<typename P>
			requires(
				// Placement子类型
				utility::variant_index_v<P, domain::Placement> != utility::invalid_variant_index ||
				// AnyFieldPlacement
				std::is_same_v<P, domain::AnyFieldPlacement> ||
				// AnyMonsterPlacement
				std::is_same_v<P, domain::AnyMonsterPlacement>
			)
		auto place(CardInstance& card, const P placement) noexcept -> optional_slot_type
		{
			if constexpr (utility::variant_index_v<P, domain::Placement> != utility::invalid_variant_index)
			{
				return this->place(card, domain::Placement{placement});
			}
			else
			{
				return this->place(card, domain::placement_of(placement));
			}
		}

		// 将卡牌实例放置到其控制者的指定位置(自动从原位置移除)
		auto place(CardInstance& card, domain::Placement placement) noexcept -> optional_slot_type;

		// 将卡牌实例放置到其控制者的指定位置(自动从原位置移除)
		auto place(CardInstance& card, domain::AnyBagPlacement placement, domain::ReturnDeckPlacement rdp) noexcept -> void;

	private:
		auto record_move(CardInstance& card, utility::EnumMask<domain::Reason> reason) noexcept -> void;

		auto place_in_graveyard(CardInstance& card, utility::EnumMask<domain::Reason> reason) noexcept -> void;

		auto release_overlays(CardInstance& card) noexcept -> void;

		template<typename P>
			requires(utility::variant_index_v<P, domain::Placement> != utility::invalid_variant_index)
		auto move_to(CardInstance& card, const domain::Player controller, const utility::EnumMask<domain::Reason> reason, const P placement) noexcept -> bool
		{
			return this->move_to(card, controller, reason, domain::Placement{placement});
		}

		auto move_to(CardInstance& card, domain::Player controller, utility::EnumMask<domain::Reason> reason, domain::Placement placement) noexcept -> bool;

		auto move_to(CardInstance& card, domain::Player controller, utility::EnumMask<domain::Reason> reason, domain::AnyBagPlacement placement, domain::ReturnDeckPlacement rdp) noexcept -> bool;

	public:
		// move_to_xxx系列返回是否执行了移动,包括同一区域内的重排
		// 直接移动附属卡时返回false
		// 宿主离开怪兽区时自动清算素材,建局和恢复用的place不执行清算

		// 将卡牌实例移动到其持有者的卡组`底部`
		auto move_to_deck(CardInstance& card, utility::EnumMask<domain::Reason> reason) noexcept -> bool;
		// 将卡牌实例移动到其持有者的卡组`顶部`
		auto move_to_deck_top(CardInstance& card, utility::EnumMask<domain::Reason> reason) noexcept -> bool;
		// 将卡牌实例移动到其持有者的额外卡组`底部`
		auto move_to_extra_deck(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::Position position = domain::Position::FACE_DOWN_DEFENSE) noexcept -> bool;
		// 将卡牌实例移动到其持有者的手牌`底部`
		auto move_to_hand(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::Position position = domain::Position::FACE_DOWN_DEFENSE) noexcept -> bool;
		// 将卡牌实例移动到其持有者的墓地`底部`
		auto move_to_graveyard(CardInstance& card, utility::EnumMask<domain::Reason> reason) noexcept -> bool;
		// 将卡牌实例移动到其持有者的除外区`底部`
		auto move_to_banished(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::Position position = domain::Position::FACE_UP_ATTACK) noexcept -> bool;

		// 将卡牌实例移动到其控制者的指定位置
		auto move_to_monster(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::MonsterPlacement placement) noexcept -> bool;
		// 将卡牌实例移动到指定控制者的指定位置
		auto move_to_monster(CardInstance& card, domain::Player controller, utility::EnumMask<domain::Reason> reason, domain::MonsterPlacement placement) noexcept -> bool;
		// 将卡牌实例移动到其控制者的指定位置
		auto move_to_extra_monster(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::ExtraMonsterPlacement placement) noexcept -> bool;
		// 将卡牌实例移动到其控制者的指定位置
		auto move_to_spell_trap(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::SpellTrapPlacement placement) noexcept -> bool;
		// 将卡牌实例移动到其控制者的指定位置
		auto move_to_field_spell(CardInstance& card, utility::EnumMask<domain::Reason> reason, domain::FieldSpellPlacement placement) noexcept -> bool;

		// ==================================================================================
		// 卡牌实例状态变换
		// ==================================================================================

		// 整体覆盖卡牌实例的全部运行时状态(快照恢复)
		// - 场地容器的位置/顺序不在这里处理:那部分由place与卡组顺序重建负责
		auto restore(CardInstance& card, CardState new_state) noexcept -> void;

		// =======================
		// 清空标记
		// =======================

		// 清空所有实例的回合内标记(回合切换时调用)
		//   清除 TURN_* 维度的效果的使用记录
		// 不清除 ONCE_* 维度的效果的使用记录
		auto clear_turn_flags() noexcept -> void;

		// =======================
		// 改变表示形式
		// =======================

		// 把场上的里侧卡翻到表侧,同时公开身份(盖放的魔陷发动时用)
		// - 只改表示形式与身份,不动场地容器与回合内标记
		auto face_up(CardInstance& card, domain::CardCode code) noexcept -> void;

		// 变更表示形式
		// 返回是否翻面(里侧→表侧)
		auto change_position(CardInstance& card, domain::Position position) noexcept -> bool;

		// =======================
		// 召唤
		// =======================

		// 反转召唤(里侧守备 → 表侧攻击)
		auto flip_summon(CardInstance& card) noexcept -> bool;

		// =======================
		// 攻击
		// =======================

		// 禁止该卡牌实例在当前回合攻击(离场或重新召唤时清除)
		auto prevent_attack(CardInstance& card) noexcept -> void;

		// 记录该卡牌实例已在当前回合宣言攻击
		auto mark_attacked(CardInstance& card) noexcept -> void;

		// =======================
		// 超量素材
		// =======================

		// 整批检查后按给定顺序附着,叠放时先承接原素材,再附着原宿主
		[[nodiscard]] auto attach_overlays(CardInstance& host, const reference_slots_type& materials) noexcept -> bool;

		// 取除一张素材作为代价,其余素材的相对次序不变
		[[nodiscard]] auto detach_overlay(CardInstance& host, CardInstance& material) noexcept -> bool;

		// =======================
		// 召唤记录
		// =======================

		// 记录卡牌实例召唤信息
		// 记录召唤(回合ID取当前回合)
		auto set_summon_record(
			CardInstance& card,
			utility::EnumMask<domain::CardSubtype> subtypes,
			domain::Player controller,
			domain::SummonMethod method,
			domain::Placement from,
			reference_slots_type materials
		) noexcept -> void;

		// =======================
		// 脚本状态(实例级)
		// =======================

	private:
		auto set_state(CardInstance& card, const ScriptStatePerCard& state) noexcept -> void;

	public:
		// 设置脚本私有数据(不存在则插入;已存在则覆盖;回合范围取并集)
		auto set_state(CardInstance& card, dsl::StateKey key, dsl::StateLifetime lifetime, ScriptStatePerCard::value_type value) noexcept -> void;
		// 设置脚本私有数据(不存在则插入;已存在则覆盖;回合范围取并集)
		auto set_state(CardInstance& card, dsl::StateKey key, dsl::StateLifetime lifetime, reference_slot_type target) noexcept -> void;
		// 手动清除一个键
		auto clear_state(CardInstance& card, dsl::StateKey key) noexcept -> void;

		// =======================
		// 效果记录
		// =======================

		// 以支付前的来源关联记账,作为代价离场后,卡名次数仍须记录
		auto record_use(const CardRelation& source, domain::Player user, const dsl::Effect& effect) noexcept -> void;
		// 按入链的逆序确认或撤回使用,已失效的实例次数不能从新记录扣除
		auto finish_use(CardInstance& card, domain::Player user, const dsl::Effect& effect, bool revoke) noexcept -> void;
	};
}
