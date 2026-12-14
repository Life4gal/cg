#pragma once

#include <array>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/slot.hpp>

namespace cg::state
{
	// ===========================================================================
	// PLACEMENT ==> ZONE
	// ===========================================================================

	[[nodiscard]] auto zone_of(const CardInstance& card) noexcept -> domain::Zone;
	[[nodiscard]] auto is_any_zone_of(const CardInstance& card, utility::EnumMask<domain::Zone> zones) noexcept -> bool;
	[[nodiscard]] auto is_zone_of(const CardInstance& card, domain::Zone zone) noexcept -> bool;
	[[nodiscard]] auto is_bag_zone(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_monster_zone(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_backrow_zone(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_field_zone(const CardInstance& card) noexcept -> bool;

	// ===========================================================================
	// PLACEMENT ==> COLUMN
	// ===========================================================================

	[[nodiscard]] auto column_of(const CardInstance& card) noexcept -> std::optional<domain::FieldColumn>;
	[[nodiscard]] auto is_any_column_of(const CardInstance& card, utility::EnumMask<domain::FieldColumn> columns) noexcept -> bool;
	[[nodiscard]] auto is_column_of(const CardInstance& card, domain::FieldColumn column) noexcept -> bool;
	[[nodiscard]] auto is_ex_column(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_pendulum_column(const CardInstance& card) noexcept -> bool;

	// ===========================================================================
	// PLACEMENT ==> POSITION
	// ===========================================================================

	[[nodiscard]] auto position_of(const CardInstance& card) noexcept -> std::optional<domain::Position>;
	[[nodiscard]] auto is_any_position_of(const CardInstance& card, utility::EnumMask<domain::Position> positions) noexcept -> bool;
	[[nodiscard]] auto is_position_of(const CardInstance& card, domain::Position position) noexcept -> bool;
	[[nodiscard]] auto is_face_up(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_face_down(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_attack(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_defense(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_face_up_attack(const CardInstance& card) noexcept -> bool;
	[[nodiscard]] auto is_face_up_defense(const CardInstance& card) noexcept -> bool;

	// ===========================================================================
	// PLACEMENT ==> LOCATION
	// ===========================================================================

	[[nodiscard]] auto location_of(const CardInstance& card) noexcept -> domain::Location;

	// ===========================================================================
	// ZONE
	// ===========================================================================

	// 怪兽区域
	class MonsterZone
	{
	public:
		using list_type = std::array<optional_slot_type, domain::total_field_columns>;
		using size_type = list_type::size_type;

	private:
		list_type list_{};

	public:
		MonsterZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto total_count() const noexcept -> size_type;
		// 空余的卡牌槽位数量
		[[nodiscard]] auto empty_count() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 表侧表示的卡牌数量
		[[nodiscard]] auto face_up_count() const noexcept -> size_type;
		// 表侧攻击表示的卡牌数量
		[[nodiscard]] auto face_up_attack_count() const noexcept -> size_type;
		// 表侧守备表示的卡牌数量
		[[nodiscard]] auto face_up_defense_count() const noexcept -> size_type;
		// 里侧表示的卡牌数量
		[[nodiscard]] auto face_down_count() const noexcept -> size_type;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定区域的卡牌实例(nullptr = 无卡牌实例)
		[[nodiscard]] auto select(domain::FieldColumn column) const noexcept -> optional_slot_type;
		// 与指定区域的卡牌实例交换,返回原卡牌
		[[nodiscard]] auto exchange(domain::FieldColumn column, optional_slot_type card) noexcept -> optional_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> reference_slots_type;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	// 魔陷区域
	class SpellTrapZone
	{
	public:
		using list_type = std::array<optional_slot_type, domain::total_field_columns>;
		using size_type = list_type::size_type;

	private:
		list_type list_{};

	public:
		SpellTrapZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto total_count() const noexcept -> size_type;
		// 空余的卡牌槽位数量
		[[nodiscard]] auto empty_count() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 表侧表示的卡牌数量
		[[nodiscard]] auto face_up_count() const noexcept -> size_type;
		// 里侧表示的卡牌数量
		[[nodiscard]] auto face_down_count() const noexcept -> size_type;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定区域的卡牌实例(nullptr = 无卡牌实例)
		[[nodiscard]] auto select(domain::FieldColumn column) const noexcept -> optional_slot_type;
		// 与指定区域的卡牌实例交换,返回原卡牌
		[[nodiscard]] auto exchange(domain::FieldColumn column, optional_slot_type card) noexcept -> optional_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> reference_slots_type;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	// 场地魔法区域
	class FieldSpellZone
	{
	public:
		using list_type = std::array<optional_slot_type, 1>;

	private:
		list_type list_{};

	public:
		FieldSpellZone() noexcept;

		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 是否是表侧表示(如果不存在卡牌则返回false)
		[[nodiscard]] auto is_face_up() const noexcept -> bool;
		// 是否是里侧表示(如果不存在卡牌则返回false)
		[[nodiscard]] auto is_face_down() const noexcept -> bool;

		// 检查是否是指定卡牌实例
		[[nodiscard]] auto is(reference_slot_type card) const noexcept -> bool;
		// 获取指定区域的卡牌实例(nullptr = 无卡牌实例)
		[[nodiscard]] auto select() const noexcept -> optional_slot_type;
		// 与指定区域的卡牌实例交换,返回原卡牌
		[[nodiscard]] auto exchange(optional_slot_type card) noexcept -> optional_slot_type;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	// 卡组区域(有序):列表末尾 = 卡组顶部,列表开头 = 卡组底部
	class DeckZone
	{
	public:
		using list_type = std::vector<reference_slot_type>;
		using size_type = list_type::size_type;

	private:
		list_type list_;

	public:
		DeckZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto size() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定索引的卡牌实例(越界返回卡组顶部卡牌)
		[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

		// 查看卡组顶部N张卡
		[[nodiscard]] auto peek(size_type count) const noexcept -> PeekDeckResult;
		// 查看卡组顶部1张卡,卡组为空返回nullptr
		[[nodiscard]] auto top() const noexcept -> optional_slot_type;

		// 添加到卡组顶部
		auto add_top(reference_slot_type card) noexcept -> void;
		// 添加到卡组底部
		auto add_bottom(reference_slot_type card) noexcept -> void;

		// 获取指定卡牌实例的索引(不存在返回null-opt)
		[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
		// 插入到指定位置:0 = 底部;越界 = 顶部
		auto insert(size_type index, reference_slot_type card) noexcept -> void;
		// 从卡组中移除指定卡牌实例,返回是否成功
		auto remove(reference_slot_type card) noexcept -> bool;

		// 切洗卡组
		// TODO: 自定义random
		auto shuffle(std::mt19937_64& random) noexcept -> void;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	// 额外卡组区域
	class ExtraDeckZone
	{
	public:
		using list_type = std::vector<reference_slot_type>;
		using size_type = list_type::size_type;

	private:
		list_type list_;

	public:
		ExtraDeckZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto size() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定索引的卡牌实例(越界返回卡组顶部卡牌)
		[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

		// 获取指定卡牌实例的索引(不存在返回null-opt)
		[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
		// 添加到额外卡组
		auto add(reference_slot_type card) noexcept -> void;
		// 从额外卡组中移除指定卡牌实例,返回是否成功
		auto remove(reference_slot_type card) noexcept -> bool;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	class HandZone
	{
	public:
		using list_type = std::vector<reference_slot_type>;
		using size_type = list_type::size_type;

	private:
		list_type list_;

	public:
		HandZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto size() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定索引的卡牌实例(越界返回手牌最右侧卡牌(也许是最左侧?))
		[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

		// 获取指定卡牌实例的索引(不存在返回null-opt)
		[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
		// 添加到手牌
		auto add(reference_slot_type card) noexcept -> void;
		// 从手牌中移除指定卡牌实例,返回是否成功
		auto remove(reference_slot_type card) noexcept -> bool;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	class GraveyardZone
	{
	public:
		using list_type = std::vector<reference_slot_type>;
		using size_type = list_type::size_type;

	private:
		list_type list_;

	public:
		GraveyardZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto size() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定索引的卡牌实例(越界返回墓地顶部卡牌(也许是底部?))
		[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

		// 获取指定卡牌实例的索引(不存在返回null-opt)
		[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
		// 添加到墓地
		auto add(reference_slot_type card) noexcept -> void;
		// 从墓地中移除指定卡牌实例,返回是否成功
		auto remove(reference_slot_type card) noexcept -> bool;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	class BanishedZone
	{
	public:
		using list_type = std::vector<reference_slot_type>;
		using size_type = list_type::size_type;

	private:
		list_type list_;

	public:
		BanishedZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto size() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定索引的卡牌实例(越界返回除外区顶部卡牌(也许是底部?))
		[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

		// 获取指定卡牌实例的索引(不存在返回null-opt)
		[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
		// 添加到除外区
		auto add(reference_slot_type card) noexcept -> void;
		// 从除外区中移除指定卡牌实例,返回是否成功
		auto remove(reference_slot_type card) noexcept -> bool;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

	// 额外怪兽区(双方共享):5格数组,只有 EX1/EX2 有效
	class ExtraMonsterZone
	{
	public:
		using list_type = std::array<optional_slot_type, domain::total_field_columns>;
		using size_type = list_type::size_type;

	private:
		list_type list_{};

	public:
		ExtraMonsterZone() noexcept;

		// 存在的卡牌数量
		[[nodiscard]] auto total_count() const noexcept -> size_type;
		// 属于指定玩家的存在的卡牌数量
		[[nodiscard]] auto total_count(domain::Player player) const noexcept -> size_type;
		// 空余的卡牌槽位数量
		[[nodiscard]] auto empty_count() const noexcept -> size_type;
		// 是否不存在任何卡牌
		[[nodiscard]] auto empty() const noexcept -> bool;
		// 是否不存在属于指定玩家的任何卡牌
		[[nodiscard]] auto empty(domain::Player player) const noexcept -> bool;

		// 表侧表示的卡牌数量
		[[nodiscard]] auto face_up_count() const noexcept -> size_type;
		// 表侧表示的指定玩家的卡牌数量
		[[nodiscard]] auto face_up_count(domain::Player player) const noexcept -> size_type;
		// 表侧攻击表示的卡牌数量
		[[nodiscard]] auto face_up_attack_count() const noexcept -> size_type;
		// 表侧攻击表示的指定玩家的卡牌数量
		[[nodiscard]] auto face_up_attack_count(domain::Player player) const noexcept -> size_type;
		// 表侧守备表示的卡牌数量
		[[nodiscard]] auto face_up_defense_count() const noexcept -> size_type;
		// 表侧守备表示的指定玩家的卡牌数量
		[[nodiscard]] auto face_up_defense_count(domain::Player player) const noexcept -> size_type;
		// 里侧表示的卡牌数量
		[[nodiscard]] auto face_down_count() const noexcept -> size_type;
		// 里侧表示的指定玩家的卡牌数量
		[[nodiscard]] auto face_down_count(domain::Player player) const noexcept -> size_type;

		// 检查是否包含指定卡牌实例
		[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
		// 获取指定区域的卡牌实例(nullptr = 无卡牌实例)
		[[nodiscard]] auto select(domain::FieldColumn column) const noexcept -> optional_slot_type;
		// 与指定区域的卡牌实例交换,返回原卡牌
		[[nodiscard]] auto exchange(domain::FieldColumn column, optional_slot_type card) noexcept -> optional_slot_type;
		// 获取区域内所有卡牌实例
		[[nodiscard]] auto select_all() const noexcept -> reference_slots_type;
		// 获取区域内指定玩家的所有卡牌实例
		[[nodiscard]] auto select_all(domain::Player player) const noexcept -> reference_slots_type;

		// 清空(恢复快照/重置对局用)
		auto clear() noexcept -> void;
	};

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

		// // 将卡从指定位置移除,返回移除是否成功
		// auto remove(domain::Player player, const CardInstance& card, domain::Location location) noexcept -> bool;
		// auto remove(domain::Player player, const CardInstance& card, domain::AnyBagLocation location) noexcept -> bool;
		// auto remove(domain::Player player, const CardInstance& card, domain::AnyFieldLocation location) noexcept -> bool;
		//
		// auto remove(domain::Player player, const CardInstance& card, domain::Placement placement) noexcept -> bool;
		// auto remove(domain::Player player, const CardInstance& card, domain::AnyBagPlacement placement) noexcept -> bool;
		// auto remove(domain::Player player, const CardInstance& card, domain::AnyFieldPlacement placement) noexcept -> bool;
	};
}
