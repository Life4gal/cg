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

	// 共享顺序存储和实例查找,各区域通过类型区分
	namespace detail
	{
		class CardListZone
		{
		public:
			using list_type = std::vector<reference_slot_type>;
			using size_type = list_type::size_type;

		private:
			list_type list_;

		protected:
			CardListZone() noexcept = default;

			CardListZone(const CardListZone&) noexcept = default;
			auto operator=(const CardListZone&) noexcept -> CardListZone& = default;
			CardListZone(CardListZone&&) noexcept = default;
			auto operator=(CardListZone&&) noexcept -> CardListZone& = default;

			~CardListZone() noexcept = default;

		public:
			// 存在的卡牌数量
			[[nodiscard]] auto size() const noexcept -> size_type;
			// 是否不存在任何卡牌
			[[nodiscard]] auto empty() const noexcept -> bool;

			// 检查是否包含指定卡牌实例
			[[nodiscard]] auto contains(reference_slot_type card) const noexcept -> bool;
			// 调用方保证 index < size()
			[[nodiscard]] auto select(size_type index) const noexcept -> reference_slot_type;
			// 获取区域内所有卡牌实例
			[[nodiscard]] auto select_all() const noexcept -> std::span<const reference_slot_type>;

			// 获取指定卡牌实例的索引(不存在返回null-opt)
			[[nodiscard]] auto index_of(reference_slot_type card) const noexcept -> std::optional<size_type>;
			// 追加到列表末尾
			auto add(reference_slot_type card) noexcept -> void;
			// 移除指定实例,返回是否成功
			auto remove(reference_slot_type card) noexcept -> bool;

			// 清空(恢复快照/重置对局用)
			auto clear() noexcept -> void;
		};
	}

	class ExtraDeckZone : public detail::CardListZone
	{
	public:
		using CardListZone::CardListZone;
	};

	class HandZone : public detail::CardListZone
	{
	public:
		using CardListZone::CardListZone;
	};

	class GraveyardZone : public detail::CardListZone
	{
	public:
		using CardListZone::CardListZone;
	};

	class BanishedZone : public detail::CardListZone
	{
	public:
		using CardListZone::CardListZone;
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
}
