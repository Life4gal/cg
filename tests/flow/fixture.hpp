#pragma once

#include <algorithm>
#include <array>
#include <random>
#include <vector>
#include <ranges>

#include <cg/domain/field.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/content/card_library.hpp>
#include <cg/flow/duel.hpp>
#include <cg/flow/player_view_builder.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace cg::test::flow_tests
{
	constexpr domain::CardCode plain_monster{70500001};
	constexpr domain::CardCode ignition_monster{70500002};
	constexpr domain::CardCode trigger_monster{70500003};
	constexpr domain::CardCode plain_spell{70500004};
	constexpr domain::CardCode self_loop_monster{70500005};
	constexpr domain::CardCode tribute_monster{70500006};
	constexpr domain::CardCode zone_locked_monster{70500007};
	constexpr domain::CardCode no_tribute_monster{70500008};
	constexpr domain::CardCode external_tribute_monster{70500009};
	constexpr domain::CardCode plain_trap{70500010};
	constexpr domain::CardCode plain_field_spell{70500011};
	constexpr domain::CardCode counter_trap{70500012};
	constexpr domain::CardCode grant_summon_spell{70500013};
	constexpr domain::CardCode weak_defense_monster{70500015};
	constexpr domain::CardCode standby_draw_monster{70500016};
	constexpr domain::CardCode damage_step_monster{70500017};
	constexpr domain::CardCode summon_negate_trap{70500018};
	constexpr domain::CardCode own_destroy_trap{70500019};
	constexpr domain::CardCode direct_attacker{70500020};
	constexpr domain::CardCode redirect_trap{70500022};
	constexpr domain::CardCode damage_step_trap_plain{70500023};
	constexpr domain::CardCode damage_step_trap_prop{70500024};
	constexpr domain::CardCode negate_attack_trap{70500025};
	constexpr domain::CardCode unevaluable_spell{70500026};
	constexpr domain::CardCode limited_monster{70500027};
	constexpr domain::CardCode limited_spell{70500028};
	constexpr domain::CardCode zero_monster{70500029};
	constexpr domain::CardCode destroy_attacker_trap{70500030};
	constexpr domain::CardCode after_calc_trap{70500031};
	constexpr domain::CardCode end_phase_trap{70500032};
	constexpr domain::CardCode quick_spell{70500033};
	constexpr domain::CardCode damage_watcher{70500034};
	constexpr domain::CardCode damage_spell{70500035};
	constexpr domain::CardCode banish_watcher{70500036};
	constexpr domain::CardCode banish_spell{70500037};
	constexpr domain::CardCode flip_summon_negate_trap{70500038};
	constexpr domain::CardCode summon_trigger_trap{70500040};
	constexpr domain::CardCode lingering_attack_monster{70300062};
	constexpr domain::CardCode disabled_effect_monster{70300063};
	constexpr domain::CardCode negate_effects_spell{70300064};
	constexpr domain::CardCode cannot_activate_spell{70300065};
	constexpr domain::CardCode reveal_spell{70500072};

	[[nodiscard]] inline auto make_deck(const std::size_t count, const domain::CardCode code) -> std::vector<domain::CardCode>
	{
		return std::vector<domain::CardCode>(count, code);
	}

	// 卡集夹具
	// - 测试用卡定义统一放在 tests/cards(CG_TEST_CARDS_DIR),不再每次写临时文件
	// - 各测试单元共用同一份定义,改脚本不用重编
	class Fixture
	{
	private:
		TestEnvironment environment_;

	public:
		Fixture()
			: environment_{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}} {}

		[[nodiscard]] auto cards() const -> content::CardSet
		{
			const auto built = environment_.library.build(
				std::array{plain_monster, ignition_monster, trigger_monster, plain_spell, self_loop_monster, tribute_monster, zone_locked_monster, no_tribute_monster, external_tribute_monster,
				           plain_trap, plain_field_spell, counter_trap, grant_summon_spell,
				           weak_defense_monster, standby_draw_monster, damage_step_monster, summon_negate_trap, own_destroy_trap, direct_attacker, redirect_trap, damage_step_trap_plain,
				           damage_step_trap_prop, negate_attack_trap, unevaluable_spell, limited_monster, limited_spell, zero_monster, destroy_attacker_trap, after_calc_trap, end_phase_trap,
				           quick_spell, damage_watcher, damage_spell, banish_watcher, banish_spell, flip_summon_negate_trap, summon_trigger_trap, lingering_attack_monster, disabled_effect_monster,
				           negate_effects_spell, cannot_activate_spell, reveal_spell}
			);
			if (!built.has_value())
			{
				for (const auto& error: built.error())
				{
					MESSAGE(error);
				}
			}
			REQUIRE(built.has_value());

			return *built;
		}
	};

	[[nodiscard]] inline auto find_zone(const flow::PlayerView& view, const domain::Player player, const domain::Zone zone) -> const flow::PlayerView::Zone&
	{
		const auto found = std::ranges::find_if(
			view.zones,
			[&](const flow::PlayerView::Zone& item) noexcept
			{
				return item.player == player && item.zone == zone;
			}
		);
		REQUIRE(found != view.zones.end());
		return *found;
	}

	[[nodiscard]] inline auto find_slot(
		const flow::PlayerView& view,
		const std::optional<domain::Player> player,
		const domain::Zone zone,
		const std::optional<domain::FieldColumn> column
	) -> const flow::PlayerView::FieldSlot&
	{
		const auto found = std::ranges::find_if(
			view.field,
			[&](const flow::PlayerView::FieldSlot& item) noexcept
			{
				return item.player == player && item.zone == zone && item.column == column;
			}
		);
		REQUIRE(found != view.field.end());
		return *found;
	}

	[[nodiscard]] inline auto hand_of(const flow::Duel& duel, const domain::Player player) -> state::reference_slots_type
	{
		const state::Query query{duel.state()};

		return query.collect_zone_card(player, domain::Zone::HAND);
	}

	[[nodiscard]] inline auto field_of(const flow::Duel& duel, const domain::Player player) -> state::reference_slots_type
	{
		constexpr utility::EnumMask zones{domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER};

		const state::Query query{duel.state()};

		return query.collect_zones_card(player, zones);
	}

	[[nodiscard]] inline auto zone_count(const flow::Duel& duel, const domain::Player player, const domain::Zone zone) -> std::size_t
	{
		const state::Query query{duel.state()};

		return query.count_zone_card(player, zone);
	}

	[[nodiscard]] inline auto life_of(const flow::Duel& duel, const domain::Player player) -> std::int32_t
	{
		const state::Query query{duel.state()};

		return query.life_points(player);
	}

	[[nodiscard]] constexpr auto main_phase_column() noexcept -> domain::FieldColumn
	{
		return domain::FieldColumn::C1;
	}

	// 把对局推进到指定阶段(不超过一圈)
	inline auto advance_to(flow::Duel& duel, const domain::Phase target) -> void
	{
		for (auto guard = 0; guard < 16; ++guard)
		{
			if (duel.turn().phase() == target)
			{
				return;
			}

			REQUIRE(duel.advance_phase().has_value());
		}

		FAIL("cannot reach the target phase");
	}
}
