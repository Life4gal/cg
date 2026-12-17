#include <cg/state/zones.hpp>

#include <algorithm>
#include <ranges>

#include <cg/state/card.hpp>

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

		[[nodiscard]] auto count_extra(
			const ExtraMonsterZone& zone,
			const std::optional<domain::Player> player,
			bool (*matches)(const CardInstance&) noexcept = nullptr
		) noexcept -> ExtraMonsterZone::size_type
		{
			ExtraMonsterZone::size_type result = 0;
			for (const auto column: domain::extra_columns)
			{
				if (const auto* card = zone.select(column);
					card && (!player.has_value() || card->controller() == *player) && (!matches || matches(*card)))
				{
					result += 1;
				}
			}
			return result;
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

	auto detail::CardListZone::size() const noexcept -> size_type
	{
		return list_.size();
	}

	auto detail::CardListZone::empty() const noexcept -> bool
	{
		return list_.empty();
	}

	auto detail::CardListZone::contains(const reference_slot_type card) const noexcept -> bool
	{
		return std::ranges::contains(list_, card);
	}

	auto detail::CardListZone::select(const size_type index) const noexcept -> reference_slot_type
	{
		LIBASSERT_DEBUG_ASSERT(index < size());
		return list_[index];
	}

	auto detail::CardListZone::select_all() const noexcept -> std::span<const reference_slot_type>
	{
		return list_;
	}

	auto detail::CardListZone::index_of(const reference_slot_type card) const noexcept -> std::optional<size_type>
	{
		const auto it = std::ranges::find(list_, card);
		if (it == list_.end())
		{
			return std::nullopt;
		}

		return static_cast<size_type>(std::ranges::distance(list_.begin(), it));
	}

	auto detail::CardListZone::add(const reference_slot_type card) noexcept -> void
	{
		LIBASSERT_DEBUG_ASSERT(!contains(card));
		list_.emplace_back(card);
	}

	auto detail::CardListZone::remove(const reference_slot_type card) noexcept -> bool
	{
		return std::erase(list_, card) != 0;
	}

	auto detail::CardListZone::clear() noexcept -> void
	{
		list_.clear();
	}

	// ============================================================================
	// ExtraMonsterZone
	// ============================================================================

	ExtraMonsterZone::ExtraMonsterZone() noexcept = default;

	auto ExtraMonsterZone::total_count() const noexcept -> size_type
	{
		return count_extra(*this, std::nullopt);
	}

	auto ExtraMonsterZone::total_count(const domain::Player player) const noexcept -> size_type
	{
		return count_extra(*this, player);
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
		return count_extra(*this, std::nullopt, is_face_up);
	}

	auto ExtraMonsterZone::face_up_count(const domain::Player player) const noexcept -> size_type
	{
		return count_extra(*this, player, is_face_up);
	}

	auto ExtraMonsterZone::face_up_attack_count() const noexcept -> size_type
	{
		return count_extra(*this, std::nullopt, is_face_up_attack);
	}

	auto ExtraMonsterZone::face_up_attack_count(const domain::Player player) const noexcept -> size_type
	{
		return count_extra(*this, player, is_face_up_attack);
	}

	auto ExtraMonsterZone::face_up_defense_count() const noexcept -> size_type
	{
		return count_extra(*this, std::nullopt, is_face_up_defense);
	}

	auto ExtraMonsterZone::face_up_defense_count(const domain::Player player) const noexcept -> size_type
	{
		return count_extra(*this, player, is_face_up_defense);
	}

	auto ExtraMonsterZone::face_down_count() const noexcept -> size_type
	{
		return count_extra(*this, std::nullopt, is_face_down);
	}

	auto ExtraMonsterZone::face_down_count(const domain::Player player) const noexcept -> size_type
	{
		return count_extra(*this, player, is_face_down);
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
}
