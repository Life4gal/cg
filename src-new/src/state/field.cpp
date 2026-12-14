#include <cg/state/field.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	auto zone_of(const CardInstance& card) noexcept -> domain::Zone
	{
		return domain::zone_of(card.placement());
	}

	auto is_any_zone_of(const CardInstance& card, const utility::EnumMask<domain::Zone> zones) noexcept -> bool
	{
		return domain::is_any_zone_of(card.placement(), zones);
	}

	auto is_zone_of(const CardInstance& card, const domain::Zone zone) noexcept -> bool
	{
		return domain::is_zone_of(card.placement(), zone);
	}

	auto is_bag_zone(const CardInstance& card) noexcept -> bool
	{
		return domain::is_bag_zone(card.placement());
	}

	auto is_monster_zone(const CardInstance& card) noexcept -> bool
	{
		return domain::is_monster_zone(card.placement());
	}

	auto is_backrow_zone(const CardInstance& card) noexcept -> bool
	{
		return domain::is_backrow_zone(card.placement());
	}

	auto is_field_zone(const CardInstance& card) noexcept -> bool
	{
		return domain::is_field_zone(card.placement());
	}

	auto column_of(const CardInstance& card) noexcept -> std::optional<domain::FieldColumn>
	{
		return domain::column_of(card.placement());
	}

	auto is_any_column_of(const CardInstance& card, const utility::EnumMask<domain::FieldColumn> columns) noexcept -> bool
	{
		return domain::is_any_column_of(card.placement(), columns);
	}

	auto is_column_of(const CardInstance& card, const domain::FieldColumn column) noexcept -> bool
	{
		return domain::is_column_of(card.placement(), column);
	}

	auto is_ex_column(const CardInstance& card) noexcept -> bool
	{
		return domain::is_ex_column(card.placement());
	}

	auto is_pendulum_column(const CardInstance& card) noexcept -> bool
	{
		return domain::is_pendulum_column(card.placement());
	}

	auto position_of(const CardInstance& card) noexcept -> std::optional<domain::Position>
	{
		return domain::position_of(card.placement());
	}

	auto is_any_position_of(const CardInstance& card, const utility::EnumMask<domain::Position> positions) noexcept -> bool
	{
		return domain::is_any_position_of(card.placement(), positions);
	}

	auto is_position_of(const CardInstance& card, const domain::Position position) noexcept -> bool
	{
		return domain::is_position_of(card.placement(), position);
	}

	auto is_face_up(const CardInstance& card) noexcept -> bool
	{
		return domain::is_face_up(card.placement());
	}

	auto is_face_down(const CardInstance& card) noexcept -> bool
	{
		return domain::is_face_down(card.placement());
	}

	auto is_attack(const CardInstance& card) noexcept -> bool
	{
		return domain::is_attack(card.placement());
	}

	auto is_defense(const CardInstance& card) noexcept -> bool
	{
		return domain::is_defense(card.placement());
	}

	auto is_face_up_attack(const CardInstance& card) noexcept -> bool
	{
		return domain::is_face_up_attack(card.placement());
	}

	auto is_face_up_defense(const CardInstance& card) noexcept -> bool
	{
		return domain::is_face_up_defense(card.placement());
	}

	auto location_of(const CardInstance& card) noexcept -> domain::Location
	{
		return domain::location_of(card.placement());
	}

	namespace
	{
		template<typename List>
		[[nodiscard]] auto count_optional(const List& list, auto (*checker)(const CardInstance& card) noexcept -> bool) noexcept -> typename List::size_type
		{
			auto available = list | std::views::filter(std::identity{});
			return std::ranges::count_if(
				available,
				checker,
				[](const optional_slot_type& card) noexcept -> const CardInstance&
				{
					return *card;
				}
			);
		}

		template<typename List>
		[[nodiscard]] auto select_all_optional(const List& list) noexcept -> reference_slots_type
		{
			auto available = list | std::views::filter(std::identity{});
			return
					available |
					std::views::transform(
						[](const optional_slot_type& card) noexcept -> reference_slot_type
						{
							return *card;
						}
					) |
					std::ranges::to<reference_slots_type>();
		}
	}

	// ============================================================================
	// MonsterZone
	// ============================================================================

	MonsterZone::MonsterZone() noexcept = default;

	auto MonsterZone::total_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[]([[maybe_unused]] const CardInstance& card) noexcept -> bool
			{
				return true;
			}
		);
	}

	auto MonsterZone::empty_count() const noexcept -> size_type
	{
		return list_.size() - total_count();
	}

	auto MonsterZone::empty() const noexcept -> bool
	{
		return total_count() == 0;
	}

	auto MonsterZone::face_up_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[](const CardInstance& card) noexcept -> bool
			{
				return is_face_up(card);
			}
		);
	}

	auto MonsterZone::face_up_attack_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[](const CardInstance& card) noexcept -> bool
			{
				return is_face_up_attack(card);
			}
		);
	}

	auto MonsterZone::face_up_defense_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[](const CardInstance& card) noexcept -> bool
			{
				return is_face_up_defense(card);
			}
		);
	}

	auto MonsterZone::face_down_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[](const CardInstance& card) noexcept -> bool
			{
				return is_face_down(card);
			}
		);
	}

	auto MonsterZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, &card.get());
	}

	auto MonsterZone::select(const domain::FieldColumn column) const noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::field_columns, column));
		return list_[domain::index_of(column)];
	}

	auto MonsterZone::exchange(const domain::FieldColumn column, const optional_slot_type card) noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::field_columns, column));
		return std::exchange(list_[domain::index_of(column)], card);
	}

	auto MonsterZone::select_all() const noexcept -> reference_slots_type
	{
		return select_all_optional(list_);
	}

	auto MonsterZone::clear() noexcept -> void
	{
		list_.fill(nullptr);
	}

	// ============================================================================
	// SpellTrapZone
	// ============================================================================

	SpellTrapZone::SpellTrapZone() noexcept = default;

	auto SpellTrapZone::total_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[](const CardInstance&) noexcept -> bool
			{
				return true;
			});
	}

	auto SpellTrapZone::empty_count() const noexcept -> size_type
	{
		return list_.size() - total_count();
	}

	auto SpellTrapZone::empty() const noexcept -> bool
	{
		return total_count() == 0;
	}

	auto SpellTrapZone::face_up_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[]([[maybe_unused]] const CardInstance& card) noexcept -> bool
			{
				return is_face_up(card);
			}
		);
	}

	auto SpellTrapZone::face_down_count() const noexcept -> size_type
	{
		return count_optional(
			list_,
			[]([[maybe_unused]] const CardInstance& card) noexcept -> bool
			{
				return is_face_down(card);
			}
		);
	}

	auto SpellTrapZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, &card.get());
	}

	auto SpellTrapZone::select(const domain::FieldColumn column) const noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::field_columns, column));
		return list_[domain::index_of(column)];
	}

	auto SpellTrapZone::exchange(const domain::FieldColumn column, const optional_slot_type card) noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::field_columns, column));
		return std::exchange(list_[domain::index_of(column)], card);
	}

	auto SpellTrapZone::select_all() const noexcept -> reference_slots_type
	{
		return select_all_optional(list_);
	}

	auto SpellTrapZone::clear() noexcept -> void
	{
		list_.fill(nullptr);
	}

	// ============================================================================
	// FieldSpellZone
	// ============================================================================

	FieldSpellZone::FieldSpellZone() noexcept = default;

	auto FieldSpellZone::empty() const noexcept -> bool
	{
		return list_.front() == nullptr;
	}

	auto FieldSpellZone::is_face_up() const noexcept -> bool
	{
		return list_.front() != nullptr && state::is_face_up(*list_.front());
	}

	auto FieldSpellZone::is_face_down() const noexcept -> bool
	{
		return list_.front() != nullptr && state::is_face_down(*list_.front());
	}

	auto FieldSpellZone::is(const reference_slot_type card) const noexcept -> bool
	{
		return list_.front() == &card.get();
	}

	auto FieldSpellZone::select() const noexcept -> optional_slot_type
	{
		return list_.front();
	}

	auto FieldSpellZone::exchange(const optional_slot_type card) noexcept -> optional_slot_type
	{
		return std::exchange(list_.front(), card);
	}

	auto FieldSpellZone::clear() noexcept -> void
	{
		list_.fill(nullptr);
	}

	// ============================================================================
	// DeckZone
	// ============================================================================

	DeckZone::DeckZone() noexcept = default;

	auto DeckZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto DeckZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto DeckZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto DeckZone::select(size_type index) const noexcept -> reference_slot_type
	{
		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		return list_[index];
	}

	auto DeckZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto DeckZone::peek(const size_type count) const noexcept -> PeekDeckResult
	{
		const auto available = std::ranges::min(count, size());

		return {.requested = count, .cards = {list_.rbegin(), list_.rbegin() + static_cast<std::ptrdiff_t>(available)}};
	}

	auto DeckZone::top() const noexcept -> optional_slot_type
	{
		if (list_.empty())
		{
			return nullptr;
		}

		return &list_.back().get();
	}

	auto DeckZone::add_top(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(card);
	}

	auto DeckZone::add_bottom(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.insert(list_.begin(), card);
	}

	auto DeckZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, card);
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto DeckZone::insert(size_type index, const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));

		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		list_.insert(list_.begin() + static_cast<std::ptrdiff_t>(index), card);
	}

	auto DeckZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto DeckZone::shuffle(std::mt19937_64& random) noexcept -> void
	{
		std::ranges::shuffle(list_, random);
	}

	auto DeckZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// ExtraDeckZone
	// ============================================================================

	ExtraDeckZone::ExtraDeckZone() noexcept = default;

	auto ExtraDeckZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto ExtraDeckZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto ExtraDeckZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto ExtraDeckZone::select(size_type index) const noexcept -> reference_slot_type
	{
		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		return list_[index];
	}

	auto ExtraDeckZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto ExtraDeckZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, std::ref(card));
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto ExtraDeckZone::add(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(card);
	}

	auto ExtraDeckZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto ExtraDeckZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// HandZone
	// ============================================================================

	HandZone::HandZone() noexcept = default;

	auto HandZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto HandZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto HandZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto HandZone::select(size_type index) const noexcept -> reference_slot_type
	{
		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		return list_[index];
	}

	auto HandZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto HandZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, card);
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto HandZone::add(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(card);
	}

	auto HandZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto HandZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// GraveyardZone
	// ============================================================================

	GraveyardZone::GraveyardZone() noexcept = default;

	auto GraveyardZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto GraveyardZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto GraveyardZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto GraveyardZone::select(size_type index) const noexcept -> reference_slot_type
	{
		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		return list_[index];
	}

	auto GraveyardZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto GraveyardZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, card);
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto GraveyardZone::add(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(card);
	}

	auto GraveyardZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto GraveyardZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// BanishedZone
	// ============================================================================

	BanishedZone::BanishedZone() noexcept = default;

	auto BanishedZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto BanishedZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto BanishedZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto BanishedZone::select(size_type index) const noexcept -> reference_slot_type
	{
		index = std::ranges::clamp(index, static_cast<size_type>(0), size());
		return list_[index];
	}

	auto BanishedZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto BanishedZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, card);
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto BanishedZone::add(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(std::ref(card));
	}

	auto BanishedZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto BanishedZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// ExtraMonsterZone
	// ============================================================================

	ExtraMonsterZone::ExtraMonsterZone() noexcept = default;

	auto ExtraMonsterZone::total_count() const noexcept -> size_type
	{
		// return count_optional(
		// 	list_,
		// 	[]([[maybe_unused]] const CardInstance& card) noexcept -> bool
		// 	{
		// 		return true;
		// 	}
		// );
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr)
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::total_count(const domain::Player player) const noexcept -> size_type
	{
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && card->controller() == player)
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::empty_count() const noexcept -> size_type
	{
		return domain::extra_columns.size() - total_count();
	}

	auto ExtraMonsterZone::empty() const noexcept -> bool
	{
		return total_count() == 0;
	}

	auto ExtraMonsterZone::empty(const domain::Player player) const noexcept -> bool
	{
		return total_count(player) == 0;
	}

	auto ExtraMonsterZone::face_up_count() const noexcept -> size_type
	{
		// return count_optional(
		// 	list_,
		// 	[](const CardInstance& card) noexcept -> bool
		// 	{
		// 		return is_face_up(card);
		// 	}
		// );
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && is_face_up(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_up_count(const domain::Player player) const noexcept -> size_type
	{
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && card->controller() == player && is_face_up(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_up_attack_count() const noexcept -> size_type
	{
		// return count_optional(
		// 	list_,
		// 	[](const CardInstance& card) noexcept -> bool
		// 	{
		// 		return is_face_up_attack(card);
		// 	}
		// );
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && is_face_up_attack(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_up_attack_count(const domain::Player player) const noexcept -> size_type
	{
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && card->controller() == player && is_face_up_attack(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_up_defense_count() const noexcept -> size_type
	{
		// return count_optional(
		// 	list_,
		// 	[](const CardInstance& card) noexcept -> bool
		// 	{
		// 		return is_face_up_defense(card);
		// 	}
		// );
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && is_face_up_defense(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_up_defense_count(const domain::Player player) const noexcept -> size_type
	{
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && card->controller() == player && is_face_up_defense(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_down_count() const noexcept -> size_type
	{
		// return count_optional(
		// 	list_,
		// 	[](const CardInstance& card) noexcept -> bool
		// 	{
		// 		return is_face_down(card);
		// 	}
		// );
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && is_face_down(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::face_down_count(const domain::Player player) const noexcept -> size_type
	{
		size_type result = 0;
		for (const auto column: domain::extra_columns)
		{
			if (const auto* card = select(column);
				card != nullptr && card->controller() == player && is_face_down(*card))
			{
				result += 1;
			}
		}
		return result;
	}

	auto ExtraMonsterZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::any_of(
			domain::extra_columns,
			[this, card](const domain::FieldColumn column) noexcept -> bool
			{
				return select(column) == &card.get();
			}
		);
	}

	auto ExtraMonsterZone::select(const domain::FieldColumn column) const noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::extra_columns, column));
		return list_[domain::index_of(column)];
	}

	auto ExtraMonsterZone::exchange(const domain::FieldColumn column, const optional_slot_type card) noexcept -> optional_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(std::ranges::contains(domain::extra_columns, column));
		return std::exchange(list_[domain::index_of(column)], card);
	}

	auto ExtraMonsterZone::select_all() const noexcept -> reference_slots_type
	{
		// return select_all_optional(list_);
		reference_slots_type result;
		for (const auto column: domain::extra_columns)
		{
			if (auto* card = select(column);
				card != nullptr)
			{
				result.emplace_back(std::ref(*card));
			}
		}
		return result;
	}

	auto ExtraMonsterZone::select_all(const domain::Player player) const noexcept -> reference_slots_type
	{
		reference_slots_type result;
		for (const auto column: domain::extra_columns)
		{
			if (auto* card = select(column);
				card != nullptr && card->controller() == player)
			{
				result.emplace_back(std::ref(*card));
			}
		}
		return result;
	}

	auto ExtraMonsterZone::clear() noexcept -> void
	{
		list_.fill(nullptr);
	}

	// ============================================================================
	// PlayerBoard
	// ============================================================================

	auto PlayerBoard::reset() noexcept -> void
	{
		life_points = 0;
		monster_zones.clear();
		spell_trap_zones.clear();
		field_spell_zone.clear();
		deck_zones.clear();
		extra_deck_zones.clear();
		hand_zones.clear();
		graveyard_zones.clear();
		banished_zones.clear();
	}

	// ============================================================================
	// Field
	// ============================================================================

	Field::Field() noexcept = default;

	auto Field::reset() noexcept -> void
	{
		std::ranges::for_each(player_boards_, &PlayerBoard::reset);

		shared_zone_.clear();
	}

	auto Field::select_board(const domain::Player player) const noexcept -> const PlayerBoard&
	{
		LIBASSERT_DEBUG_ASSERT(std::to_underlying(player) < player_boards_.size());
		return player_boards_[std::to_underlying(player)];
	}

	auto Field::select_board(const domain::Player player) noexcept -> PlayerBoard&
	{
		LIBASSERT_DEBUG_ASSERT(std::to_underlying(player) < player_boards_.size());
		return player_boards_[std::to_underlying(player)];
	}

	// ==================================================================================
	// 场地
	// ==================================================================================

	auto Field::player_board(const domain::Player player) const noexcept -> const PlayerBoard&
	{
		return select_board(player);
	}

	auto Field::extra_monster_zone() const noexcept -> const ExtraMonsterZone&
	{
		return shared_zone_;
	}

	auto Field::set_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> value) noexcept -> void
	{
		select_board(player).life_points = value;
	}

	auto Field::life_points(const domain::Player player) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		return select_board(player).life_points;
	}

	auto Field::change_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void
	{
		select_board(player).life_points += delta;
	}

	auto Field::shuffle_deck(const domain::Player player, std::mt19937_64& random) noexcept -> void
	{
		select_board(player).deck_zones.shuffle(random);
	}

	// ============================================================================
	// 区域统计
	// ============================================================================

	auto Field::is_zone_empty(const domain::Zone zone) const noexcept -> bool
	{
		return is_zones_empty(utility::EnumMask{zone});
	}

	auto Field::is_zone_empty(const domain::Player player, const domain::Zone zone) const noexcept -> bool
	{
		return is_zones_empty(player, utility::EnumMask{zone});
	}

	auto Field::is_zones_empty(const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(zones) == 0;
	}

	auto Field::is_zones_empty(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> bool
	{
		return count_zones_card(player, zones) == 0;
	}

	auto Field::count_zone_empty_card(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::MONSTER:
			{
				return board.monster_zones.empty_count();
			}
			case domain::Zone::SPELL_TRAP:
			{
				return board.spell_trap_zones.empty_count();
			}
			case domain::Zone::FIELD_SPELL:
			{
				return board.field_spell_zone.empty() ? 1 : 0;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				return shared_zone_.empty_count();
			}
			case domain::Zone::NOT_EXIST:
			case domain::Zone::DECK:
			case domain::Zone::EXTRA_DECK:
			case domain::Zone::HAND:
			case domain::Zone::GRAVEYARD:
			case domain::Zone::BANISHED:
			{
				return 0;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::count_zones_empty_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return std::ranges::fold_left(
			domain::zones,
			size_type{0},
			[this, player, zones](const size_type total, const domain::Zone zone) noexcept -> size_type
			{
				if (!zones.contains(zone))
				{
					return total;
				}

				return total + count_zone_empty_card(player, zone);
			}
		);
	}

	auto Field::count_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				return 0;
			}
			case domain::Zone::DECK:
			{
				return board.deck_zones.size();
			}
			case domain::Zone::EXTRA_DECK:
			{
				return board.extra_deck_zones.size();
			}
			case domain::Zone::HAND:
			{
				return board.hand_zones.size();
			}
			case domain::Zone::GRAVEYARD:
			{
				return board.graveyard_zones.size();
			}
			case domain::Zone::BANISHED:
			{
				return board.banished_zones.size();
			}
			case domain::Zone::MONSTER:
			{
				return board.monster_zones.total_count();
			}
			case domain::Zone::SPELL_TRAP:
			{
				return board.spell_trap_zones.total_count();
			}
			case domain::Zone::FIELD_SPELL:
			{
				return board.field_spell_zone.empty() ? 0 : 1;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				return shared_zone_.total_count();
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::count_zone_card_controlled(const domain::Player player, const domain::Zone zone) const noexcept -> size_type
	{
		if (zone == domain::Zone::EXTRA_MONSTER)
		{
			return shared_zone_.total_count(player);
		}

		return count_zone_card(player, zone);
	}

	auto Field::count_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return std::ranges::fold_left(
			domain::zones,
			size_type{0},
			[this, player, zones](const size_type total, const domain::Zone zone) noexcept -> size_type
			{
				if (!zones.contains(zone))
				{
					return total;
				}

				return total + count_zone_card(player, zone);
			}
		);
	}

	auto Field::count_zones_card_controlled(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return std::ranges::fold_left(
			domain::zones,
			size_type{0},
			[this, player, zones](const size_type total, const domain::Zone zone) noexcept -> size_type
			{
				if (!zones.contains(zone))
				{
					return total;
				}

				return total + count_zone_card_controlled(player, zone);
			}
		);
	}

	auto Field::count_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> size_type
	{
		return count_zones_card_controlled(domain::Player::FIRST, zones) + count_zones_card_controlled(domain::Player::SECOND, zones);
	}

	// ============================================================================
	// 空位
	// ============================================================================

	namespace
	{
		template<typename InLocationType, typename OutLocationType = InLocationType, typename Columns, typename Zone>
			requires std::is_constructible_v<OutLocationType, InLocationType>
		auto do_collect_empty_zone(const Columns& columns, const Zone& zone, std::vector<OutLocationType>& out) noexcept -> void
		{
			for (const auto column: columns)
			{
				if (const auto* card = zone.select(column);
					card == nullptr)
				{
					out.emplace_back(InLocationType{.column = column});
				}
			}
		}
	}

	auto Field::collect_empty_zone(const domain::Player player, const domain::Zone zone, std::vector<domain::Location>& out) const noexcept -> void
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			case domain::Zone::DECK:
			case domain::Zone::EXTRA_DECK:
			case domain::Zone::HAND:
			case domain::Zone::GRAVEYARD:
			case domain::Zone::BANISHED:
			{
				break;
			}
			case domain::Zone::MONSTER:
			{
				do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
				break;
			}
			case domain::Zone::SPELL_TRAP:
			{
				do_collect_empty_zone<domain::SpellTrapLocation>(domain::field_columns, board.spell_trap_zones, out);
				break;
			}
			case domain::Zone::FIELD_SPELL:
			{
				if (board.field_spell_zone.empty())
				{
					out.emplace_back(domain::FieldSpellLocation{});
				}
				break;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
				break;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				break;
			}
		}
	}

	auto Field::collect_empty_zone(const domain::Player player, const domain::Zone zone) const noexcept -> std::vector<domain::Location>
	{
		std::vector<domain::Location> out;
		collect_empty_zone(player, zone, out);
		return out;
	}

	auto Field::collect_empty_zones(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> std::vector<domain::Location>
	{
		std::vector<domain::Location> out;
		for (const auto zone: domain::zones)
		{
			if (zones.contains(zone))
			{
				collect_empty_zone(player, zone, out);
			}
		}
		return out;
	}

	auto Field::collect_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::MonsterLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::MonsterLocation> out;
		do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
		return out;
	}

	auto Field::collect_extra_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::ExtraMonsterLocation>
	{
		std::ignore = player;

		std::vector<domain::ExtraMonsterLocation> out;
		do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
		return out;
	}

	auto Field::collect_any_monster_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::AnyMonsterLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::AnyMonsterLocation> out;
		do_collect_empty_zone<domain::MonsterLocation>(domain::field_columns, board.monster_zones, out);
		do_collect_empty_zone<domain::ExtraMonsterLocation>(domain::extra_columns, shared_zone_, out);
		return out;
	}

	auto Field::collect_spell_trap_empty_zone(const domain::Player player) const noexcept -> std::vector<domain::SpellTrapLocation>
	{
		const auto& board = select_board(player);

		std::vector<domain::SpellTrapLocation> out;
		do_collect_empty_zone<domain::SpellTrapLocation>(domain::field_columns, board.spell_trap_zones, out);
		return out;
	}

	// ============================================================================
	// 获取区域卡牌实例
	// ============================================================================

	auto Field::collect_zone_card(const domain::Player player, const domain::Zone zone, reference_slots_type& out) const noexcept -> void
	{
		const auto& board = select_board(player);

		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				break;
			}
			case domain::Zone::DECK:
			{
				out.append_range(board.deck_zones.select_all());
				break;
			}
			case domain::Zone::EXTRA_DECK:
			{
				out.append_range(board.extra_deck_zones.select_all());
				break;
			}
			case domain::Zone::HAND:
			{
				out.append_range(board.hand_zones.select_all());
				break;
			}
			case domain::Zone::GRAVEYARD:
			{
				out.append_range(board.graveyard_zones.select_all());
				break;
			}
			case domain::Zone::BANISHED:
			{
				out.append_range(board.banished_zones.select_all());
				break;
			}
			case domain::Zone::MONSTER:
			{
				out.append_range(board.monster_zones.select_all());
				break;
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				out.append_range(shared_zone_.select_all(player));
				break;
			}
			case domain::Zone::SPELL_TRAP:
			{
				out.append_range(board.spell_trap_zones.select_all());
				break;
			}
			case domain::Zone::FIELD_SPELL:
			{
				if (const auto* card = board.field_spell_zone.select();
					card != nullptr)
				{
					out.emplace_back(std::ref(*card));
				}
				break;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto Field::collect_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones, reference_slots_type& out) const noexcept -> void
	{
		for (const auto zone: domain::zones)
		{
			if (zones.contains(zone))
			{
				collect_zone_card(player, zone, out);
			}
		}
	}

	auto Field::collect_zone_card(const domain::Player player, const domain::Zone zone) const noexcept -> reference_slots_type
	{
		reference_slots_type out;
		collect_zone_card(player, zone, out);
		return out;
	}

	auto Field::collect_zones_card(const domain::Player player, const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		reference_slots_type out;
		collect_zones_card(player, zones, out);
		return out;
	}

	auto Field::collect_zones_card(const utility::EnumMask<domain::Zone> zones) const noexcept -> reference_slots_type
	{
		auto first = collect_zones_card(domain::Player::FIRST, zones);
		auto second = collect_zones_card(domain::Player::SECOND, zones);

		first.append_range(std::move(second));
		return first;
	}

	// ============================================================================
	// 获取位置卡牌实例
	// ============================================================================

	auto Field::is_location_empty(const domain::Location location) const noexcept -> bool
	{
		return is_location_empty(domain::Player::FIRST, location) && is_location_empty(domain::Player::SECOND, location);
	}

	auto Field::is_location_empty(const domain::Player player, const domain::Location location) const noexcept -> bool
	{
		return select_location_card(player, location) == nullptr;
	}

	auto Field::select_location_card(const domain::Player player, const domain::Location location) const noexcept -> optional_slot_type
	{
		const auto& board = select_board(player);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
					[&](const domain::DeckLocation& l) noexcept -> optional_slot_type
					{
						return &board.deck_zones.select(l.index).get();
					},
					[&](const domain::ExtraDeckLocation& l) noexcept -> optional_slot_type
					{
						return &board.extra_deck_zones.select(l.index).get();
					},
					[&](const domain::HandLocation& l) noexcept -> optional_slot_type
					{
						return &board.hand_zones.select(l.index).get();
					},
					[&](const domain::GraveyardLocation& l) noexcept -> optional_slot_type
					{
						return &board.graveyard_zones.select(l.index).get();
					},
					[&](const domain::BanishedLocation& l) noexcept -> optional_slot_type
					{
						return &board.banished_zones.select(l.index).get();
					},
					[&](const domain::MonsterLocation& l) noexcept -> optional_slot_type
					{
						return board.monster_zones.select(l.column);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> optional_slot_type
					{
						return shared_zone_.select(l.column);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> optional_slot_type
					{
						return board.spell_trap_zones.select(l.column);
					},
					[&](const domain::FieldSpellLocation&) noexcept -> optional_slot_type
					{
						return board.field_spell_zone.select();
					},
			},
			location
		);
	}

	// ============================================================================
	// 卡牌实例位置变换
	// ============================================================================

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::Location location) noexcept -> optional_slot_type
	{
		auto& board = select_board(player);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> optional_slot_type
					{
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> optional_slot_type
					{
						board.deck_zones.add_bottom(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> optional_slot_type
					{
						board.extra_deck_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> optional_slot_type
					{
						board.hand_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> optional_slot_type
					{
						board.graveyard_zones.add(card);
						return nullptr;
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> optional_slot_type
					{
						board.banished_zones.add(card);
						return nullptr;
					},
					[&](const domain::MonsterLocation& l) noexcept -> optional_slot_type
					{
						return board.monster_zones.exchange(l.column, &card);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> optional_slot_type
					{
						return shared_zone_.exchange(l.column, &card);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> optional_slot_type
					{
						return board.spell_trap_zones.exchange(l.column, &card);
					},
					[&]([[maybe_unused]] const domain::FieldSpellLocation& l) noexcept -> optional_slot_type
					{
						return board.field_spell_zone.exchange(&card);
					},
			},
			location
		);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyBagLocation location, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		auto& board = select_board(player);

		std::visit(
			utility::Overloaded
			{
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> void
					{
						if (rdp == domain::ReturnDeckPlacement::TOP)
						{
							board.deck_zones.add_top(card);
						}
						else
						{
							board.deck_zones.add_bottom(card);
						}
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> void
					{
						board.extra_deck_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> void
					{
						board.hand_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> void
					{
						board.graveyard_zones.add(card);
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> void
					{
						board.banished_zones.add(card);
					},
			},
			location
		);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyFieldLocation location) noexcept -> optional_slot_type
	{
		return place(player, card, domain::location_of(location));
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::Placement placement) noexcept -> optional_slot_type
	{
		const auto location = domain::location_of(placement);

		return place(player, card, location);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		const auto location = domain::direct_location_of(placement);

		return place(player, card, location, rdp);
	}

	auto Field::place(const domain::Player player, const CardInstance& card, const domain::AnyFieldPlacement placement) noexcept -> optional_slot_type
	{
		const auto location = domain::direct_location_of(placement);

		return place(player, card, location);
	}

	auto Field::remove(const CardInstance& card) noexcept -> bool
	{
		const auto placement = card.placement();
		const auto location = domain::location_of(placement);
		const auto controller = card.controller();

		auto& board = select_board(controller);

		return std::visit(
			utility::Overloaded
			{
					[&](const domain::NotExistLocation&) noexcept -> bool
					{
						return true;
					},
					[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> bool
					{
						return board.deck_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> bool
					{
						return board.extra_deck_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> bool
					{
						return board.hand_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> bool
					{
						return board.graveyard_zones.remove(card);
					},
					[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> bool
					{
						return board.banished_zones.remove(card);
					},
					[&](const domain::MonsterLocation& l) noexcept -> bool
					{
						return board.monster_zones.exchange(l.column, nullptr);
					},
					[&](const domain::ExtraMonsterLocation& l) noexcept -> bool
					{
						return shared_zone_.exchange(l.column, nullptr);
					},
					[&](const domain::SpellTrapLocation& l) noexcept -> bool
					{
						return board.spell_trap_zones.exchange(l.column, nullptr);
					},
					[&]([[maybe_unused]] const domain::FieldSpellLocation& l) noexcept -> bool
					{
						return board.field_spell_zone.exchange(nullptr);
					},
			},
			location
		);
	}

	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::Location location) noexcept -> bool
	// {
	// 	auto& board = select_board(player);
	//
	// 	return std::visit(
	// 		utility::Overloaded
	// 		{
	// 				[&](const domain::NotExistLocation&) noexcept -> bool
	// 				{
	// 					return true;
	// 				},
	// 				[&]([[maybe_unused]] const domain::DeckLocation& l) noexcept -> bool
	// 				{
	// 					return board.deck_zones.remove(card);
	// 				},
	// 				[&]([[maybe_unused]] const domain::ExtraDeckLocation& l) noexcept -> bool
	// 				{
	// 					return board.extra_deck_zones.remove(card);
	// 				},
	// 				[&]([[maybe_unused]] const domain::HandLocation& l) noexcept -> bool
	// 				{
	// 					return board.hand_zones.remove(card);
	// 				},
	// 				[&]([[maybe_unused]] const domain::GraveyardLocation& l) noexcept -> bool
	// 				{
	// 					return board.graveyard_zones.remove(card);
	// 				},
	// 				[&]([[maybe_unused]] const domain::BanishedLocation& l) noexcept -> bool
	// 				{
	// 					return board.banished_zones.remove(card);
	// 				},
	// 				[&](const domain::MonsterLocation& l) noexcept -> bool
	// 				{
	// 					return board.monster_zones.exchange(l.column, nullptr);
	// 				},
	// 				[&](const domain::ExtraMonsterLocation& l) noexcept -> bool
	// 				{
	// 					return shared_zone_.exchange(l.column, nullptr);
	// 				},
	// 				[&](const domain::SpellTrapLocation& l) noexcept -> bool
	// 				{
	// 					return board.spell_trap_zones.exchange(l.column, nullptr);
	// 				},
	// 				[&]([[maybe_unused]] const domain::FieldSpellLocation& l) noexcept -> bool
	// 				{
	// 					return board.field_spell_zone.exchange(nullptr);
	// 				},
	// 		},
	// 		location
	// 	);
	// }
	//
	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::AnyBagLocation location) noexcept -> bool
	// {
	// 	auto& board = select_board(player);
	//
	// 	return std::visit(
	// 		utility::Overloaded
	// 		{
	// 				[&](const domain::DeckLocation&) noexcept -> bool
	// 				{
	// 					return board.deck_zones.remove(card);
	// 				},
	// 				[&](const domain::ExtraDeckLocation&) noexcept -> bool
	// 				{
	// 					return board.extra_deck_zones.remove(card);
	// 				},
	// 				[&](const domain::HandLocation&) noexcept -> bool
	// 				{
	// 					return board.hand_zones.remove(card);
	// 				},
	// 				[&](const domain::GraveyardLocation&) noexcept -> bool
	// 				{
	// 					return board.graveyard_zones.remove(card);
	// 				},
	// 				[&](const domain::BanishedLocation&) noexcept -> bool
	// 				{
	// 					return board.banished_zones.remove(card);
	// 				},
	// 		},
	// 		location
	// 	);
	// }
	//
	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::AnyFieldLocation location) noexcept -> bool
	// {
	// 	auto& board = select_board(player);
	//
	// 	return std::visit(
	// 		utility::Overloaded
	// 		{
	// 				[&](const domain::MonsterLocation& l) noexcept -> bool
	// 				{
	// 					return board.monster_zones.exchange(l.column, nullptr);
	// 				},
	// 				[&](const domain::ExtraMonsterLocation& l) noexcept -> bool
	// 				{
	// 					return shared_zone_.exchange(l.column, nullptr);
	// 				},
	// 				[&](const domain::SpellTrapLocation& l) noexcept -> bool
	// 				{
	// 					return board.spell_trap_zones.exchange(l.column, nullptr);
	// 				},
	// 				[&](const domain::FieldSpellLocation&) noexcept -> bool
	// 				{
	// 					return board.field_spell_zone.exchange(nullptr);
	// 				},
	// 		},
	// 		location
	// 	);
	// }
	//
	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::Placement placement) noexcept -> bool
	// {
	// 	const auto location = domain::location_of(placement);
	//
	// 	return remove(player, card, location);
	// }
	//
	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::AnyBagPlacement placement) noexcept -> bool
	// {
	// 	const auto location = domain::direct_location_of(placement);
	//
	// 	return remove(player, card, location);
	// }
	//
	// auto Field::remove(const domain::Player player, const CardInstance& card, const domain::AnyFieldPlacement placement) noexcept -> bool
	// {
	// 	const auto location = domain::direct_location_of(placement);
	//
	// 	return remove(player, card, location);
	// }
}
