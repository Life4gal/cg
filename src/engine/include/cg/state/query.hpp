#pragma once

#include <cg/state/state.hpp>

namespace cg::state
{
	class Query
	{
	public:
		using size_type = Field::size_type;

	private:
		std::reference_wrapper<const State> state_;

		[[nodiscard]] auto get_data() const noexcept -> State::QueryData;
		[[nodiscard]] auto get_card_state(const CardInstance& card) const noexcept -> const CardState&;

		// 该视角下,指定玩家该区域的"看不到张数"
		[[nodiscard]] auto count_hidden_card(domain::Player player, domain::Zone zone) const noexcept -> size_type;
		// 该视角下,指定玩家该区域的"看不到张数"
		[[nodiscard]] auto count_hidden_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> size_type;

	public:
		explicit Query(const State& state) noexcept;

		// =========================================================================================================
		// 测试用
		// =========================================================================================================

		[[nodiscard]] auto test_player_board(domain::Player player) const noexcept -> const PlayerBoard&;

		// =========================================================================================================
		// 卡牌实例
		// =========================================================================================================

		// 所有卡牌实例
		[[nodiscard]] auto instances() const noexcept -> reference_slots_type;

		// 效果是否还能再使用(脚本声明的每个维度都没到上限)
		// - 实例维度(TURN_PER_CARD / ONCE_PER_CARD):直接读本卡记录
		// - 卡名维度(TURN_PER_NAME / ONCE_PER_DUEL):按"同卡密 + 使用时的玩家"聚合全部实例
		[[nodiscard]] auto can_use(const CardInstance& card, const dsl::Effect& effect) const noexcept -> bool;

		// 该卡是否在本回合盖放,能否发动由流程层按卡种判定
		[[nodiscard]] auto set_this_turn(reference_slot_type card) const noexcept -> bool;

		// 该卡的效果是否被无效化(例如被`效果遮蔽者`影响)
		[[nodiscard]] auto effects_negated(const CardInstance& card) const noexcept -> bool;

		// 该卡是否无法发动效果(例如被`真龙皇 法·王·兽`影响)(奠)
		[[nodiscard]] auto cannot_activate_effects(const CardInstance& card) const noexcept -> bool;

		// 有没有这个键(不看载荷)
		[[nodiscard]] auto has_state(const CardInstance& card, dsl::StateKey key) const noexcept -> bool;
		// 脚本私有状态
		// - 整数载荷;没写过或载荷不是整数时返回0
		[[nodiscard]] auto state(const CardInstance& card, dsl::StateKey key) const noexcept -> ScriptStatePerCard::value_type;
		// 这个键的载荷是否就是target(没写过、或载荷不是卡时返回false)
		[[nodiscard]] auto state_card(const CardInstance& card, dsl::StateKey key, const CardInstance& target) const noexcept -> bool;

		// =========================================================================================================
		// 状态
		// =========================================================================================================

		// 获取当前回合ID
		[[nodiscard]] auto turn_id() const noexcept -> domain::TurnId;

		// 获取隐藏数据(该视角下看不到的张数)
		[[nodiscard]] auto hidden_data() const noexcept -> const HiddenData&;

		// 获取玩家级脚本状态
		[[nodiscard]] auto player_states() const noexcept -> const std::array<ScriptStatePerPlayerList, 2>&;

		// 玩家身上有没有这个键
		[[nodiscard]] auto has_player_state(domain::Player player, dsl::StateKey key) const noexcept -> bool;
		// 玩家级脚本状态;没写过返回0
		[[nodiscard]] auto player_state(domain::Player player, dsl::StateKey key) const noexcept -> ScriptStatePerPlayer::value_type;

		// 获取持续修饰
		[[nodiscard]] auto lingering_modifiers() const noexcept -> const LingeringModifierList&;

		// 本回合各席已成功使用的卡名限次召唤手续
		[[nodiscard]] auto limited_special_summons() const noexcept -> const State::summon_limits_type&;
		[[nodiscard]] auto used_summon_procedure(domain::Player player, domain::CardCode code) const noexcept -> bool;

		// =========================================================================================================
		// 场地
		// =========================================================================================================

		// 获取指定玩家的生命值
		[[nodiscard]] auto life_points(domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>;
		// 一次返回所有LP <= 0的玩家,供效果伤害和战斗伤害判定双方是否同时败北
		[[nodiscard]] auto players_without_life_points() const noexcept -> utility::EnumMask<domain::Player>;

		// ================================================================
		// 区域统计
		// ================================================================

		// 指定区域是否为空
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto is_zone_empty(domain::Zone zone) const noexcept -> bool;
		// 指定玩家的指定区域是否为空
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto is_zone_empty(domain::Player player, domain::Zone zone) const noexcept -> bool;

		// 指定区域是否为空
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto is_zones_empty(utility::EnumMask<domain::Zone> zones) const noexcept -> bool;
		// 指定玩家的指定区域是否为空
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto is_zones_empty(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> bool;

		// 指定区域是否为满
		[[nodiscard]] auto is_zone_full(domain::Zone zone) const noexcept -> bool;
		// 指定玩家的指定区域是否为满
		[[nodiscard]] auto is_zone_full(domain::Player player, domain::Zone zone) const noexcept -> bool;

		// 指定区域是否为满
		[[nodiscard]] auto is_zones_full(utility::EnumMask<domain::Zone> zones) const noexcept -> bool;
		// 指定玩家的指定区域是否为满
		[[nodiscard]] auto is_zones_full(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> bool;

		// 获取指定玩家指定区域的空位数量 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回0
		[[nodiscard]] auto count_zone_empty_card(domain::Player player, domain::Zone zone) const noexcept -> Field::size_type;
		// 获取指定玩家指定区域的空位数量 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回0
		[[nodiscard]] auto count_zones_empty_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type;

		// 获取指定玩家指定区域的卡牌数量(已知 + 该视角看不到的部分)
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zone_card(domain::Player player, domain::Zone zone) const noexcept -> Field::size_type;
		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto count_zone_card_controlled(domain::Player player, domain::Zone zone) const noexcept -> Field::size_type;

		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zones_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type;
		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto count_zones_card_controlled(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type;
		// 获取指定区域的卡牌数量
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zones_card(utility::EnumMask<domain::Zone> zones) const noexcept -> Field::size_type;

		// ==================================================================================
		// 获取区域空位
		// ==================================================================================

		// 获取指定玩家指定区域的空位 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回空
		// 如果是额外怪兽区,则只要是空位就算
		[[nodiscard]] auto collect_empty_zone(domain::Player player, domain::Zone zone) const noexcept -> std::vector<domain::Location>;
		// 获取指定玩家指定区域的空位 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回空
		// 如果是额外怪兽区,则只要是空位就算
		[[nodiscard]] auto collect_empty_zones(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> std::vector<domain::Location>;

		// 获取指定玩家主要怪兽区域的空位
		[[nodiscard]] auto collect_monster_empty_zone(domain::Player player) const noexcept -> std::vector<domain::MonsterLocation>;
		// 获取指定玩家额外怪兽区域的空位
		[[nodiscard]] auto collect_extra_monster_empty_zone(domain::Player player) const noexcept -> std::vector<domain::ExtraMonsterLocation>;
		// 获取指定玩家任意怪兽区域的空位
		[[nodiscard]] auto collect_any_monster_empty_zone(domain::Player player) const noexcept -> std::vector<domain::AnyMonsterLocation>;
		// 获取指定玩家魔陷区域的空位
		[[nodiscard]] auto collect_spell_trap_empty_zone(domain::Player player) const noexcept -> std::vector<domain::SpellTrapLocation>;

		// ==================================================================================
		// 获取区域卡牌实例
		// ==================================================================================

		// 获取指定玩家指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zone_card(domain::Player player, domain::Zone zone) const noexcept -> reference_slots_type;
		// 获取指定玩家指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zones_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type;
		// 获取指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zones_card(utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type;

		// 查看卡组顶部N张卡
		[[nodiscard]] auto deck_peek(domain::Player player, size_type count) const noexcept -> PeekDeckResult;
		// 查看卡组顶部1张卡,卡组为空返回nullptr
		[[nodiscard]] auto deck_top(domain::Player player) const noexcept -> optional_slot_type;

		// ==================================================================================
		// 获取位置卡牌实例
		// ==================================================================================

		template<typename L>
			requires(
				// Location子类型
				utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index ||
				// AnyFieldLocation
				std::is_same_v<L, domain::AnyFieldLocation> ||
				// AnyMonsterLocation
				std::is_same_v<L, domain::AnyMonsterLocation>
			)
		[[nodiscard]] auto is_location_empty(const L l) const noexcept -> bool
		{
			if constexpr (utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index)
			{
				return this->is_location_empty(domain::Location{l});
			}
			else
			{
				return this->is_location_empty(domain::location_of(l));
			}
		}

		// 检查双方玩家某个位置是否为空(不存在卡牌实例) -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义
		// TODO: 这个接口不应存在,或者有更明确的意义
		// 对于`槽位卡牌非可选`区域: 总是返回false
		// 对于`槽位卡牌可选`区域: 这个接口检查的是相同的列,例如检查双方各自的第二列,如果是要判断某一列双方都不存在卡牌实例,则需要进行列换算(例如我方第二列是对方第四列)
		[[nodiscard]] auto is_location_empty(domain::Location location) const noexcept -> bool;

		template<typename L>
			requires(
				// Location子类型
				utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index ||
				// AnyFieldLocation
				std::is_same_v<L, domain::AnyFieldLocation> ||
				// AnyMonsterLocation
				std::is_same_v<L, domain::AnyMonsterLocation>
			)
		[[nodiscard]] auto is_location_empty(const domain::Player player, const L l) const noexcept -> bool
		{
			if constexpr (utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index)
			{
				return this->is_location_empty(player, domain::Location{l});
			}
			else
			{
				return this->is_location_empty(player, domain::location_of(l));
			}
		}

		// 指定玩家指定位置是否为空 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回false
		[[nodiscard]] auto is_location_empty(domain::Player player, domain::Location location) const noexcept -> bool;

		template<typename L>
			requires(
				// Location子类型
				utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index ||
				// AnyFieldLocation
				std::is_same_v<L, domain::AnyFieldLocation> ||
				// AnyMonsterLocation
				std::is_same_v<L, domain::AnyMonsterLocation>
			)
		[[nodiscard]] auto select_location_card(const domain::Player player, const L l) const noexcept -> optional_slot_type
		{
			if constexpr (utility::variant_index_v<L, domain::Location> != utility::invalid_variant_index)
			{
				return this->select_location_card(player, domain::Location{l});
			}
			else
			{
				return this->select_location_card(player, domain::location_of(l));
			}
		}

		// 获取指定玩家指定位置的卡牌实例
		[[nodiscard]] auto select_location_card(domain::Player player, domain::Location location) const noexcept -> optional_slot_type;
	};
}
