#pragma once

#include <cg/state/zones.hpp>

namespace cg::state
{
	// ===========================================================================
	// PLAYER BOARD
	// ===========================================================================

	// 玩家面板(不含额外怪兽区)
	class PlayerBoard
	{
	public:
		// 生命值
		std::underlying_type_t<domain::AttackDefense> life_points{0};
		// 主要怪兽区
		MonsterZone monster_zones{};
		// 魔陷区
		SpellTrapZone spell_trap_zones{};
		// 场地魔法区
		FieldSpellZone field_spell_zone{};
		// 卡组
		DeckZone deck_zones{};
		// 额外卡组
		ExtraDeckZone extra_deck_zones{};
		// 手牌
		HandZone hand_zones{};
		// 墓地
		GraveyardZone graveyard_zones{};
		// 除外区
		BanishedZone banished_zones{};

		// 清空全部区域与生命值(恢复快照/重置对局用)
		auto reset() noexcept -> void;
	};

	// ===========================================================================
	// FIELD
	// ===========================================================================

	// 游戏场地
	class Field
	{
	public:
		using player_boards_type = std::array<PlayerBoard, 2>;
		using size_type = DeckZone::size_type;

	private:
		player_boards_type player_boards_;
		ExtraMonsterZone shared_zone_;

		[[nodiscard]] auto select_board(domain::Player player) const noexcept -> const PlayerBoard&;
		[[nodiscard]] auto select_board(domain::Player player) noexcept -> PlayerBoard&;

	public:
		Field() noexcept;

		// 清空全部区域与生命值(恢复快照/重置对局用)
		auto reset() noexcept -> void;

		// ==================================================================================
		// 场地
		// ==================================================================================

		// 获取指定玩家的面板
		[[nodiscard]] auto player_board(domain::Player player) const noexcept -> const PlayerBoard&;
		// 获取额外怪兽区(双方共享)
		[[nodiscard]] auto extra_monster_zone() const noexcept -> const ExtraMonsterZone&;

		// 设置指定玩家的生命值
		auto set_life_points(domain::Player player, std::underlying_type_t<domain::AttackDefense> value) noexcept -> void;
		// 获取指定玩家的生命值
		[[nodiscard]] auto life_points(domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>;
		// 改变指定玩家的生命值
		auto change_life_points(domain::Player player, std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void;

		// 切洗指定玩家的卡组
		// TODO: 自定义random
		auto shuffle_deck(domain::Player player, std::mt19937_64& random) noexcept -> void;

		// ==================================================================================
		// 区域统计
		// ==================================================================================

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

		// 获取指定玩家指定区域的空位数量 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回0
		[[nodiscard]] auto count_zone_empty_card(domain::Player player, domain::Zone zone) const noexcept -> size_type;
		// 获取指定玩家指定区域的空位数量 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回0
		[[nodiscard]] auto count_zones_empty_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> size_type;

		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zone_card(domain::Player player, domain::Zone zone) const noexcept -> size_type;
		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto count_zone_card_controlled(domain::Player player, domain::Zone zone) const noexcept -> size_type;

		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zones_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> size_type;
		// 获取指定玩家指定区域的卡牌数量
		// 如果是额外怪兽区,则要求控制者为指定玩家
		[[nodiscard]] auto count_zones_card_controlled(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> size_type;
		// 获取指定区域的卡牌数量
		// 如果是额外怪兽区,则只要在额外怪兽区就算,不论控制者
		[[nodiscard]] auto count_zones_card(utility::EnumMask<domain::Zone> zones) const noexcept -> size_type;

		// ==================================================================================
		// 获取区域空位
		// ==================================================================================

	private:
		auto collect_empty_zone(domain::Player player, domain::Zone zone, std::vector<domain::Location>& out) const noexcept -> void;

	public:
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

	private:
		auto collect_zone_card(domain::Player player, domain::Zone zone, reference_slots_type& out) const noexcept -> void;
		auto collect_zones_card(domain::Player player, utility::EnumMask<domain::Zone> zones, reference_slots_type& out) const noexcept -> void;

	public:
		// 获取指定玩家指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zone_card(domain::Player player, domain::Zone zone) const noexcept -> reference_slots_type;
		// 获取指定玩家指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zones_card(domain::Player player, utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type;
		// 获取指定区域的所有卡牌实例
		[[nodiscard]] auto collect_zones_card(utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type;

		// ==================================================================================
		// 获取位置卡牌实例
		// ==================================================================================

		// 指定位置是否为空 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回false
		// TODO: 这个接口不应存在,或者有更明确的意义
		// 对于`槽位卡牌非可选`区域: 总是返回false
		// 对于`槽位卡牌可选`区域: 这个接口检查的是相同的列,例如检查双方各自的第二列,如果是要判断某一列双方都不存在卡牌实例,则需要进行列换算(例如我方第二列是对方第四列)
		[[nodiscard]] auto is_location_empty(domain::Location location) const noexcept -> bool;
		// 指定玩家指定位置是否为空 -- 仅对怪兽区/额外怪兽区/魔陷区/场地魔法区有意义,其他区域一律返回false
		[[nodiscard]] auto is_location_empty(domain::Player player, domain::Location location) const noexcept -> bool;

		// 获取指定玩家指定位置的卡牌实例
		[[nodiscard]] auto select_location_card(domain::Player player, domain::Location location) const noexcept -> optional_slot_type;

		// ==================================================================================
		// 卡牌实例位置变换
		// ==================================================================================

		// 将卡牌实例放入指定玩家的指定位置(不处理原位置),返回被覆盖的卡牌实例
		// 对于 卡组/额外卡组/手牌/墓地/除外区 总是返回nullptr,因为放置到这些区域不会覆盖任何卡牌实例
		auto place(domain::Player player, const CardInstance& card, domain::Location location) noexcept -> optional_slot_type;
		// 将卡牌实例放入指定玩家的指定位置(不处理原位置)
		// rdp仅对卡组有效
		auto place(domain::Player player, const CardInstance& card, domain::AnyBagLocation location, domain::ReturnDeckPlacement rdp) noexcept -> void;
		// 将卡牌实例放入指定玩家的指定位置(不处理原位置),返回被覆盖的卡牌实例
		auto place(domain::Player player, const CardInstance& card, domain::AnyFieldLocation location) noexcept -> optional_slot_type;

		// 将卡牌实例放入指定玩家的指定位置(不处理原位置),返回被覆盖的卡牌实例
		// 对于 卡组/额外卡组/手牌/墓地/除外区 总是返回nullptr,因为放置到这些区域不会覆盖任何卡牌实例
		auto place(domain::Player player, const CardInstance& card, domain::Placement placement) noexcept -> optional_slot_type;
		// 将卡牌实例放入指定玩家的指定位置(不处理原位置)
		// rdp仅对卡组有效
		auto place(domain::Player player, const CardInstance& card, domain::AnyBagPlacement placement, domain::ReturnDeckPlacement rdp) noexcept -> void;
		// 将卡牌实例放入指定玩家的指定位置(不处理原位置),返回被覆盖的卡牌实例
		auto place(domain::Player player, const CardInstance& card, domain::AnyFieldPlacement placement) noexcept -> optional_slot_type;

		// 将卡牌实例从其所处位置移除
		// 理论上总是返回true,除非其记录的位置错误
		auto remove(const CardInstance& card) noexcept -> bool;
	};
}
