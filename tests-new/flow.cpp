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
#include <cg/flow/duel_session.hpp>
#include <cg/flow/player_view.hpp>

#include "support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using namespace cg::test;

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

	[[nodiscard]] auto make_deck(const std::size_t count, const domain::CardCode code) -> std::vector<domain::CardCode>
	{
		return std::vector<domain::CardCode>(count, code);
	}

	// 卡集夹具
	// - 测试用卡定义统一放在 tests-new/cards(CG_TEST_CARDS_DIR),不再每次写临时文件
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

	[[nodiscard]] auto find_zone(const flow::PlayerView& view, const domain::Player player, const domain::Zone zone) -> const flow::PlayerView::Zone&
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

	[[nodiscard]] auto find_slot(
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

	[[nodiscard]] auto hand_of(const flow::Duel& duel, const domain::Player player) -> state::reference_slots_type
	{
		const state::Query query{duel.state()};

		return query.collect_zone_card(player, domain::Zone::HAND);
	}

	[[nodiscard]] auto field_of(const flow::Duel& duel, const domain::Player player) -> state::reference_slots_type
	{
		constexpr utility::EnumMask zones{domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER};

		const state::Query query{duel.state()};

		return query.collect_zones_card(player, zones);
	}

	[[nodiscard]] auto zone_count(const flow::Duel& duel, const domain::Player player, const domain::Zone zone) -> std::size_t
	{
		const state::Query query{duel.state()};

		return query.count_zone_card(player, zone);
	}

	[[nodiscard]] auto life_of(const flow::Duel& duel, const domain::Player player) -> std::int32_t
	{
		const state::Query query{duel.state()};

		return query.life_points(player);
	}

	[[nodiscard]] constexpr auto main_phase_column() noexcept -> domain::FieldColumn
	{
		return domain::FieldColumn::C1;
	}

	// 把对局推进到指定阶段(不超过一圈)
	auto advance_to(flow::Duel& duel, const domain::Phase target) -> void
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

TEST_CASE("flow::Duel 初始化")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 1234;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};

	REQUIRE(duel.initialize().has_value());
	CHECK(duel.initialized());
	CHECK_FALSE(duel.outcome().has_value());

	CHECK(duel.turn().turn_player() == domain::Player::FIRST);
	CHECK(duel.turn().phase() == domain::Phase::DRAW);
	CHECK(duel.turn().is_first_turn());

	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		CHECK(hand_of(duel, player).size() == 5);
		CHECK(zone_count(duel, player, domain::Zone::DECK) == 35);
		CHECK(life_of(duel, player) == 8000);
	}

	CHECK(duel.handles().size() == 80);

	// 重复初始化被拒绝
	CHECK(duel.initialize().error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel C3 链后与请求退出阶段时的优先权")
{
	const Fixture fixture{};
	class PhaseSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			CHECK_FALSE(duel->can_advance_phase().has_value());
			return TestSelector::choose_chain(decision);
		}
	};
	PhaseSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(12, plain_trap);
	config.decks[1] = make_deck(12, quick_spell);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, config.first).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	SUBCASE("无新事件的链后由回合玩家先响应,放过后对方可以另起连锁")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		auto snapshot = duel.snapshot();
		const auto handle = duel.handles().handle_of(hand_of(duel, domain::Player::SECOND).front());
		REQUIRE(handle.has_value());
		snapshot.state.cards.at(*handle).code = lingering_attack_monster;
		REQUIRE(duel.restore(snapshot).has_value());
		const auto monster = duel.handles().resolve(*handle);
		REQUIRE(monster.has_value());
		REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		// 加攻击力不产生事件。先放过原链的两次响应,再放过链后自己的快速效果
		selector.chain_passes = 3;
		selector.chain_accepts = 1;
		REQUIRE(duel.activate(*monster, {.code = lingering_attack_monster, .index = 0}).has_value());
		REQUIRE(selector.chain_windows.size() == 7);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1, 0, 0, 1, 1, 0});
		REQUIRE_FALSE(selector.chain_windows[2].empty());
		CHECK(selector.chain_windows[2].front().effect.code == quick_spell);
		REQUIRE(selector.chain_windows[3].size() == 1);
		CHECK(selector.chain_windows[3].front().effect.code == plain_trap);
		CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == 1);
	}

	SUBCASE("盖放魔陷与改变表示形式后由回合玩家先响应")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		const auto card = hand_of(duel, domain::Player::SECOND).front();
		SUBCASE("盖放速攻魔法")
		{
			REQUIRE(duel.set_spell_trap(card, placement).has_value());
		}
		SUBCASE("表侧攻击变更为表侧守备")
		{
			auto snapshot = duel.snapshot();
			const auto handle = duel.handles().handle_of(card);
			REQUIRE(handle.has_value());
			auto& monster = snapshot.state.cards.at(*handle);
			monster.code = plain_monster;
			monster.placement = domain::MonsterPlacement{.column = main_phase_column(), .position = domain::Position::FACE_UP_ATTACK};
			REQUIRE(duel.restore(snapshot).has_value());
			REQUIRE(duel.change_position(*duel.handles().resolve(*handle), domain::Position::FACE_UP_DEFENSE).has_value());
		}
		REQUIRE(selector.chain_windows.size() == 2);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 0});
		REQUIRE_FALSE(selector.chain_windows.front().empty());
		CHECK(selector.chain_windows.front().front().effect.code == quick_spell);
		REQUIRE(selector.chain_windows.back().size() == 1);
		CHECK(selector.chain_windows.back().front().effect.code == plain_trap);
	}

	SUBCASE("请求退出时返回非法响应,保留阶段和原盖卡")
	{
		advance_to(duel, domain::Phase::MAIN_1);
		selector.invalid_chain_index = true;
		selector.chain_accepts = 1;
		const auto before = duel.hash();
		const auto result = duel.advance_phase();
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
		CHECK(duel.hash() == before);
		CHECK(state::is_face_down(trap));
		CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
	}

	SUBCASE("请求退出阶段时对方发动,处理后仍在原阶段")
	{
		auto phase = domain::Phase::MAIN_1;
		SUBCASE("主要阶段 1") {}
		SUBCASE("战斗阶段")
		{
			phase = domain::Phase::BATTLE;
		}
		SUBCASE("主要阶段 2")
		{
			phase = domain::Phase::MAIN_2;
		}
		advance_to(duel, phase);
		selector.chain_windows.clear();
		selector.chain_lengths.clear();
		selector.chain_accepts = 1;
		REQUIRE(duel.advance_phase().has_value());
		CHECK(duel.turn().phase() == phase);
		CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
		REQUIRE(selector.chain_windows.size() == 4);
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 1, 1, 0});
		REQUIRE(selector.chain_windows.front().size() == 1);
		CHECK(selector.chain_windows.front().front().source == trap);
		// 对方发动后回合玩家可以连锁,结算后又由回合玩家先响应
		for (const auto index: {1, 3})
		{
			REQUIRE_FALSE(selector.chain_windows[index].empty());
			CHECK(selector.chain_windows[index].front().effect.code == quick_spell);
		}
		const auto next = duel.turn().next_phase();
		REQUIRE(next.has_value());
		REQUIRE(duel.advance_phase().has_value());
		CHECK(duel.turn().phase() == *next);
	}
}

TEST_CASE("flow::Duel C3 请求退出主要阶段时对方发动陷阱决胜,不再推进阶段")
{
	constexpr domain::CardCode damage{70500043};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.life_points = 1000;
	config.decks[0] = make_deck(8, damage);
	config.decks[1] = make_deck(8, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_accepts = 1;
	REQUIRE(duel.advance_phase().has_value());
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == config.first);
	CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
}

TEST_CASE("flow::Duel C3 结束阶段效果处理后才按最终手牌数调整")
{
	constexpr domain::CardCode cyclone{5318639};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, end_phase_trap, plain_spell, cyclone});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(14, plain_monster);
	config.decks[1] = make_deck(14, plain_monster);
	bool draw = true;
	SUBCASE("六张时发动结束阶段陷阱抽一张") {}
	SUBCASE("七张时从手牌发动旋风破坏盖卡")
	{
		draw = false;
	}
	// 从手牌中取一张预置为已盖放的魔陷
	config.hand_size = draw ? 7 : 8;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	auto& backrow = snapshot.state.cards.at(*duel.handles().handle_of(hand.front()));
	backrow.code = draw ? end_phase_trap : plain_spell;
	backrow.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	if (!draw)
	{
		snapshot.state.cards.at(*duel.handles().handle_of(hand.back())).code = cyclone;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(hand_of(duel, config.first).size() == (draw ? 6 : 7));
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == (draw ? 7 : 6));
	CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == (draw ? 1 : 2));
	REQUIRE(duel.advance_phase().has_value());
	CHECK(hand_of(duel, config.first).size() == 6);
	CHECK(zone_count(duel, config.first, domain::Zone::GRAVEYARD) == 2);
}

TEST_CASE("flow::Duel C3 调整手牌时弃掉白石")
{
	constexpr domain::CardCode legend{79814787};
	constexpr domain::CardCode ancient{71039903};
	auto stone = legend;
	SUBCASE("传说的白石必发检索后再次调整") {}
	SUBCASE("太古的白石不能在手牌调整后发动")
	{
		stone = ancient;
	}
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, quick_spell});
	REQUIRE(cards.has_value());
	class StoneSelector final : public TestSelector
	{
	public:
		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			for (const auto card: decision.candidates)
			{
				if (card.get().code() == domain::CardCode{79814787} || card.get().code() == domain::CardCode{71039903})
				{
					return execution::Group{state::reference_slots_type{card}};
				}
			}
			return TestSelector::select_cards(decision);
		}
	};
	StoneSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	config.hand_size = 7;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	snapshot.state.cards.at(*duel.handles().handle_of(hand.front())).code = stone;
	snapshot.state.cards.at(*duel.handles().handle_of(hand.back())).code = quick_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	selector.chain_lengths.clear();
	selector.chain_windows.clear();
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	CHECK(hand_of(duel, config.first).size() == 6);
	if (stone == ancient)
	{
		CHECK(selector.chain_windows.empty());
		CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 3);
		const auto grave = state::Query{duel.state()}.collect_zone_card(config.first, domain::Zone::GRAVEYARD);
		REQUIRE(grave.size() == 1);
		CHECK(grave.front().get().code() == ancient);
		return;
	}
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 2);
	// 允许连锁白石,处理完不再空链询问速攻魔法
	CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1});
	REQUIRE(selector.chain_windows.size() == 2);
	REQUIRE(selector.chain_windows.back().size() == 1);
	CHECK(selector.chain_windows.back().front().effect.code == quick_spell);
	const auto grave = state::Query{duel.state()}.collect_zone_card(config.first, domain::Zone::GRAVEYARD);
	REQUIRE(grave.size() == 2);
	for (const auto card: grave)
	{
		CHECK(card.get().move_provenance().reason.contains(domain::Reason::RULE));
		CHECK(card.get().move_provenance().reason.contains(domain::Reason::DISCARD));
	}
}

TEST_CASE("flow::Duel D2 太古的白石在结束阶段逐张另开连锁")
{
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode alternative{38517737};
	constexpr domain::CardCode hole{53129443};
	constexpr domain::CardCode thunder{4178474};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, alternative, hole, thunder});
	REQUIRE(cards.has_value());

	class StoneSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		bool pass_first{};
		std::vector<domain::Player> offered{};
		std::vector<std::size_t> counts{};
		std::vector<domain::Player> summoned{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			const auto choices = decision.candidates;
			const auto stones = std::ranges::count_if(choices,
			                                          [](const auto& choice) noexcept
			                                          {
				                                          return choice.effect.code == domain::CardCode{71039903};
			                                          });
			if (stones != 0)
			{
				CHECK(duel->turn().phase() == domain::Phase::END);
				CHECK(decision.length == 0);
				const auto entries = duel->expand(flow::CatalogAction::ACTIVATE);
				CHECK(std::ranges::count(entries, true, &flow::CatalogEntry::available) == stones);
				offered.push_back(decision.player);
				counts.push_back(static_cast<std::size_t>(stones));
				if (pass_first && offered.size() == 1)
				{
					return std::nullopt;
				}
			}
			if (duel->turn().phase() == domain::Phase::END && decision.length == 0 && !choices.empty())
			{
				const auto& choice = choices.back();
				CHECK(duel->can_activate(choice.source, choice.effect).has_value());
				return choices.size() - 1;
			}
			return std::nullopt;
		}

		[[nodiscard]] auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::MonsterLocation> override
		{
			CHECK(decision.card.get().code() == domain::CardCode{89631139});
			summoned.push_back(decision.player);
			return TestSelector::select_monster_location(decision);
		}

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			for (const auto card: decision.candidates)
			{
				if (state::zone_of(card) == domain::Zone::DECK)
				{
					CHECK(card.get().code() == domain::CardCode{89631139});
				}
			}
			return TestSelector::select_cards(decision);
		}
	};

	StoneSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, first);
	const auto spell = *duel.handles().handle_of(hand.front());
	const auto source = *duel.handles().handle_of(hand.back());
	auto& magic = snapshot.state.cards.at(spell);
	magic.code = hole;
	const auto place_stone = [&](const flow::Handle handle, const domain::FieldColumn column)
	{
		auto& record = snapshot.state.cards.at(handle);
		record.code = stone;
		record.placement = domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK};
	};
	place_stone(source, domain::FieldColumn::C1);
	auto& deck = snapshot.state.player_boards[0].deck_zones;
	snapshot.state.cards.at(deck.front()).code = alternative;
	std::vector<domain::Player> expected{first};
	std::vector<domain::Player> offers{first};
	std::vector<std::size_t> counts{1};
	SUBCASE("黑洞同时送墓两张,由玩家先选后一张")
	{
		place_stone(*duel.handles().handle_of(hand[1]), domain::FieldColumn::C2);
		expected = {first, first};
		offers = expected;
		counts = {2, 1};
	}
	SUBCASE("回合玩家先放过,对方连续处理两张,回合玩家仍可发动")
	{
		const auto other = hand_of(duel, second);
		place_stone(*duel.handles().handle_of(other.front()), domain::FieldColumn::C1);
		place_stone(*duel.handles().handle_of(other.back()), domain::FieldColumn::C2);
		selector.pass_first = true;
		expected = {second, second, first};
		offers = {first, second, second, first};
		counts = {1, 2, 1, 1};
	}
	SUBCASE("双方放过,下个回合不能再用上回合送墓的白石")
	{
		selector.pass_first = true;
		expected.clear();
	}
	SUBCASE("只有亚白龙时不询问")
	{
		for (const auto handle: deck)
		{
			snapshot.state.cards.at(handle).code = alternative;
		}
		expected.clear();
		offers.clear();
		counts.clear();
	}
	SUBCASE("两张白石只有一个合法候选,第一条连锁处理后不再询问")
	{
		place_stone(*duel.handles().handle_of(hand[1]), domain::FieldColumn::C2);
		for (const auto handle: deck | std::views::drop(1))
		{
			snapshot.state.cards.at(handle).code = alternative;
		}
		snapshot.state.cards.at(deck.front()).code = dragon;
		counts = {2};
	}
	SUBCASE("雷破在结束阶段将白石送墓,处理后再起链")
	{
		magic.code = thunder;
		magic.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	if (magic.code == hole)
	{
		REQUIRE(duel.activate(*duel.handles().resolve(spell), {.code = hole, .index = 0}).has_value());
		CHECK_FALSE(duel.can_activate(*duel.handles().resolve(source), {.code = stone, .index = 0}).has_value());
	}
	CHECK(selector.offered.empty());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.offered == offers);
	CHECK(selector.counts == counts);
	CHECK(selector.summoned == expected);
	CHECK(state::zone_of(*duel.handles().resolve(source)) == domain::Zone::GRAVEYARD);
	const auto settled = duel.snapshot();
	const auto hash = duel.hash();
	REQUIRE(duel.restore(settled).has_value());
	CHECK(duel.hash() == hash);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.offered == offers);
	CHECK(selector.summoned == expected);
}

TEST_CASE("flow::Duel D2 太古的白石只需留墓至发动时,再次送墓可以再发动")
{
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode torrential{53582587};
	// 仅模拟呼声在连锁中以攻击表示苏生白石,不涉及永续陷阱和怪兽之间的关联
	constexpr domain::CardCode revive{70500062};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, torrential, revive});
	REQUIRE(cards.has_value());

	class ReviveSelector final : public TestSelector
	{
	public:
		bool revive_first{};
		std::vector<domain::CardCode> activated{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			const auto choices = decision.candidates;
			if (choices.empty())
			{
				return std::nullopt;
			}
			if (activated.empty())
			{
				CHECK(choices.size() == 2);
			}
			const auto first = revive_first ? domain::CardCode{70500062} : domain::CardCode{71039903};
			const auto index = choices.size() == 2 && choices.front().effect.code != first ? 1u : 0u;
			const auto code = choices[index].effect.code;
			CHECK(decision.length == (code == domain::CardCode{70500062} && !revive_first ? 1 : 0));
			activated.push_back(code);
			return index;
		}
	};
	ReviveSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 7;
	config.decks[0] = make_deck(12, dragon);
	config.decks[1] = make_deck(12, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto record = [&](const std::size_t index) -> flow::Snapshot::CardState&
	{
		return snapshot.state.cards.at(*duel.handles().handle_of(hand[index]));
	};
	record(0).code = stone;
	record(0).placement = domain::GraveyardPlacement{};
	record(0).move_provenance.turn_id = snapshot.turn_id;
	record(1).code = revive;
	record(1).placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	std::vector<domain::CardCode> expected{stone, revive};
	std::size_t occupied = 0;
	std::size_t summons = 1;
	SUBCASE("先苏生白石,失去发动机会")
	{
		selector.revive_first = true;
		expected = {revive};
		summons = 0;
	}
	SUBCASE("连锁苏生白石,仍能从卡组特殊召唤") {}
	SUBCASE("连锁苏生占满主怪兽区,不再选卡")
	{
		occupied = 4;
		summons = 0;
	}
	SUBCASE("发动前已经没有空位")
	{
		occupied = 5;
		expected.clear();
		summons = 0;
	}
	SUBCASE("激流葬将苏生的白石再送墓,重新开链")
	{
		record(2).code = torrential;
		record(2).placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE};
		expected = {stone, revive, torrential, stone};
		summons = 2;
	}
	for (std::size_t index = 0; index < occupied; ++index)
	{
		record(index + 2).placement = domain::MonsterPlacement{.column = domain::field_columns[index], .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.activated == expected);
	CHECK(selector.calls == (expected.empty() ? 0 : 1) + summons);
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 5 - summons);
}

TEST_CASE("flow::Duel C3 结束阶段手牌调整")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.hand_size = 7;
	config.seed = 1234;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};

	REQUIRE(duel.initialize().has_value());
	REQUIRE(hand_of(duel, domain::Player::FIRST).size() == 7);

	// 进入结束阶段时还不调整,结束回合前才弃掉超过 6 张的部分
	advance_to(duel, domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == 7);
	selector.decline_selection = true;
	CHECK_FALSE(duel.advance_phase().has_value());
	CHECK(duel.turn().phase() == domain::Phase::END);
	CHECK(hand_of(duel, config.first).size() == 7);
	selector.decline_selection = false;
	REQUIRE(duel.advance_phase().has_value());

	CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 33);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 8);

	// 对手回合的调整不影响自己:对手抽 1 后 8 张,自己结束阶段弃 2
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	CHECK(hand_of(duel, domain::Player::SECOND).size() == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 2);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 7);
}

TEST_CASE("flow::HandleTable 边界转换")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	config.seed = 42;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!hand.empty());

	const auto card = hand.front();
	const auto handle = duel.handles().handle_of(card);
	REQUIRE(handle.has_value());

	const auto resolved = duel.handles().resolve(*handle);
	REQUIRE(resolved.has_value());
	CHECK(&resolved->get() == &card.get());

	CHECK_FALSE(duel.handles().resolve(flow::Handle{flow::Handle::invalid}).has_value());
	CHECK_FALSE(duel.handles().resolve(flow::Handle{10000}).has_value());
}

TEST_CASE("flow::Duel 通常召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 7;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!first_hand.empty());
	const auto beast = first_hand.front();

	// 抽卡阶段不能通常召唤
	CHECK(duel.can_normal_summon(beast, main_phase_column()).error().reason == domain::RejectReason::WRONG_PHASE);
	CHECK_FALSE(duel.normal_summon(beast, main_phase_column(), false).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);

	advance_to(duel, domain::Phase::MAIN_1);

	REQUIRE(duel.can_normal_summon(beast, main_phase_column()).has_value());
	REQUIRE(duel.normal_summon(beast, main_phase_column(), false).has_value());

	CHECK(state::zone_of(beast.get()) == domain::Zone::MONSTER);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);

	const auto& record = beast.get().summon_record();
	CHECK(record.controller == domain::Player::FIRST);
	CHECK(record.method == domain::SummonMethod::NORMAL);
	CHECK(record.turn_id == duel.turn().turn_id());

	// 本回合第二次通常召唤被拒绝
	const auto second = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::FieldColumn other{domain::FieldColumn::C2};
	CHECK(duel.can_normal_summon(second, other).error().reason == domain::RejectReason::ALREADY_PERFORMED);
	CHECK_FALSE(duel.normal_summon(second, other, false).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
}

TEST_CASE("flow::Duel 非法召唤不留副作用")
{
	const Fixture fixture{};
	TestSelector selector{};

	// 手牌只有魔法
	flow::DuelConfig config{};
	config.decks[0] = {plain_spell};
	config.decks[1] = {plain_spell};
	config.hand_size = 1;
	config.seed = 3;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!first_hand.empty());
	const auto spell = first_hand.front();

	CHECK(duel.can_normal_summon(spell, main_phase_column()).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK_FALSE(duel.normal_summon(spell, main_phase_column(), false).has_value());
	CHECK(state::zone_of(spell.get()) == domain::Zone::HAND);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(!opponent_hand.empty());
	CHECK(duel.can_normal_summon(opponent_hand.front(), main_phase_column()).error().reason == domain::RejectReason::NOT_YOUR_TURN);
}

TEST_CASE("flow::Turn 第一回合阶段顺序与回合切换")
{
	flow::Turn turn{domain::Player::FIRST};

	REQUIRE(turn.is_first_turn());
	CHECK(turn.turn_player() == domain::Player::FIRST);
	CHECK(turn.phase() == domain::Phase::DRAW);

	// 第一回合:抽卡 → 准备 → 主要1 → 结束(无战斗阶段)
	const auto first_order = turn.available_phase_order();
	REQUIRE(first_order.size() == 4);
	CHECK(first_order[2] == domain::Phase::MAIN_1);
	CHECK(first_order[3] == domain::Phase::END);

	REQUIRE(turn.advance_phase());
	REQUIRE(turn.advance_phase());
	REQUIRE(turn.advance_phase());
	CHECK(turn.phase() == domain::Phase::END);
	CHECK_FALSE(turn.advance_phase());

	REQUIRE(turn.end_turn());
	CHECK(turn.turn_player() == domain::Player::SECOND);
	CHECK_FALSE(turn.is_first_turn());
	CHECK(turn.phase() == domain::Phase::DRAW);
	CHECK(turn.available_phase_order().size() == 6);
}

TEST_CASE("flow::Duel 双方起手从洗切后的卡组顶部抽取")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, ignition_monster, plain_spell, tribute_monster, plain_trap};
	config.decks[1] = config.decks[0];
	config.hand_size = 0;
	config.seed = 5;

	flow::Duel shuffled{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(shuffled.initialize().has_value());

	config.hand_size = 2;
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto code_of = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};

	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		const auto& before = state::Query{shuffled.state()}.test_player_board(player).deck_zones;
		const auto& after = state::Query{duel.state()}.test_player_board(player).deck_zones;
		REQUIRE(before.size() == 5);
		CHECK(std::ranges::is_permutation(hand_of(duel, player), before.select_all().last(config.hand_size), {}, code_of, code_of));
		CHECK(std::ranges::equal(after.select_all(), before.select_all().first(before.size() - config.hand_size), {}, code_of, code_of));
	}
}

TEST_CASE("flow::Duel 抽卡阶段与卡组耗尽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 5;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手第一回合不抽卡
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);

	// 结束先手回合 → 后手回合入场抽 1
	advance_to(duel, domain::Phase::END);
	const auto top = state::Query{duel.state()}.test_player_board(domain::Player::SECOND).deck_zones.top();
	REQUIRE(top != nullptr);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);
	CHECK(state::zone_of(*top) == domain::Zone::HAND);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 34);

	// 卡组耗尽:手牌抽完后卡组为空,再进入抽卡阶段即判负
	flow::DuelConfig exhausted{};
	exhausted.decks[0] = {plain_monster};
	exhausted.decks[1] = {plain_monster};
	exhausted.hand_size = 1;
	exhausted.seed = 11;

	flow::Duel short_duel{fixture.cards(), execution::DecisionDriver{selector.wait}, exhausted};
	REQUIRE(short_duel.initialize().has_value());
	CHECK(zone_count(short_duel, domain::Player::FIRST, domain::Zone::DECK) == 0);

	// 先手结束 → 后手抽卡阶段:卡组为空 → 先手胜
	advance_to(short_duel, domain::Phase::END);
	REQUIRE(short_duel.advance_phase().has_value());
	REQUIRE(short_duel.outcome().has_value());
	CHECK_FALSE(short_duel.outcome()->is_draw());
	CHECK(short_duel.outcome()->winner == domain::Player::FIRST);
	CHECK(short_duel.outcome()->reason == domain::WinReason::DECK_OUT);
}

TEST_CASE("flow::Duel 直接攻击造成伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 9;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 → 结束回合
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker_card = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker_card, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:直接结束回合(不召唤)
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手进入战斗阶段:直接攻击
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.can_declare_direct_attack(attacker_card).has_value());
	REQUIRE(duel.declare_direct_attack(attacker_card).has_value());

	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 同一怪兽本回合不能再次攻击
	CHECK(duel.can_declare_direct_attack(attacker_card).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 怪兽互攻同归于尽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 13;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手召唤
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手召唤
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手战斗阶段:攻击后手怪兽(双方1000/1000 → 互相破坏,无伤害)
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(defender.get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 发动怪兽效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, ignition_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	// 效果抽1
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 34);
}

TEST_CASE("flow::Duel 手牌魔法可以发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_spell, plain_spell, plain_spell};
	config.decks[1] = {plain_spell, plain_spell};
	config.hand_size = 1;
	config.seed = 19;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_spell, .index = 0};

	// 目录里给出这条候选且可用
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(activations.size() == 1);
	CHECK(activations.front().available);
	CHECK(std::get<flow::ActivateAction>(activations.front().action).card == *duel.handles().handle_of(source));

	// 手牌魔法:落场 → 发动 → 结算 → 送墓
	const auto top = state::Query{duel.state()}.test_player_board(domain::Player::FIRST).deck_zones.top();
	REQUIRE(top != nullptr);
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	CHECK(state::zone_of(source.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);

	// 效果抽1:手牌仍是1张,卡组少1张
	CHECK(state::zone_of(*top) == domain::Zone::HAND);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 1);
}

TEST_CASE("flow::Duel 手牌陷阱不能直接发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_trap, plain_trap};
	config.decks[1] = {plain_trap, plain_trap};
	config.hand_size = 1;
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_trap, .index = 0};

	CHECK(duel.can_activate(source, effect).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK_FALSE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(source.get()) == domain::Zone::HAND);
	CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());
}

TEST_CASE("flow::Duel B3 盖放陷阱:当回合不能发动,下回合可以")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_trap, plain_trap, plain_trap};
	config.decks[1] = {plain_monster, plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_trap, .index = 0};

	// 目录给出盖放候选(魔陷列 × 空列数)
	const auto set_entries = duel.expand(flow::CatalogAction::SET_SPELL_TRAP);
	REQUIRE(set_entries.size() == 5);
	CHECK(std::ranges::all_of(set_entries, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));

	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());

	// 里侧在魔陷区
	CHECK(state::zone_of(trap.get()) == domain::Zone::SPELL_TRAP);
	CHECK(state::is_face_down(trap.get()));

	// 当回合不能发动
	CHECK(duel.can_activate(trap, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
	CHECK_FALSE(duel.activate(trap, effect).has_value());

	// 过一手回来:可以发动,翻到表侧,结算后进墓
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	REQUIRE(duel.can_activate(trap, effect).has_value());
	REQUIRE(duel.activate(trap, effect).has_value());

	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel 盖放落点受卡种限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_field_spell, plain_field_spell};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto field_spell = hand_of(duel, domain::Player::FIRST).front();

	// 场地魔法盖在魔陷列:拒绝;盖在场地魔法区:可以
	constexpr domain::Placement column{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	constexpr domain::Placement field_zone{domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE}};

	CHECK(duel.can_set_spell_trap(field_spell, column).error().reason == domain::RejectReason::INVALID_TARGET);
	REQUIRE(duel.can_set_spell_trap(field_spell, field_zone).has_value());

	// 目录里也只给场地魔法区那一条
	const auto set_entries = duel.expand(flow::CatalogAction::SET_SPELL_TRAP);
	REQUIRE(set_entries.size() == 1);
	CHECK(std::get<flow::SetSpellTrapAction>(set_entries.front().action).placement.index() == field_zone.index());
}

TEST_CASE("flow::Duel 手牌场地魔法发动后留场")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_field_spell, plain_field_spell};
	config.decks[1] = {plain_field_spell, plain_field_spell};
	config.hand_size = 1;
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_field_spell, .index = 0};

	REQUIRE(duel.activate(source, effect).has_value());

	// 场地魔法留在场地魔法区,不进墓
	CHECK(state::zone_of(source.get()) == domain::Zone::FIELD_SPELL);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel 召唤成功时点触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, trigger_monster);
	config.decks[1] = make_deck(40, trigger_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto summoned = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

	// 召唤成功 → 触发 → 结算 → 抽 1
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 34);
}

TEST_CASE("flow::Duel 结算产生的事件开启下一轮时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, self_loop_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 第一轮:效果破坏自身 -> 送墓触发特招回场(产生新事件)
	// 第二轮:特招成功触发 -> 回复1000
	constexpr dsl::EffectRef effect{.code = self_loop_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());

	CHECK(life_of(duel, domain::Player::FIRST) == 9000);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
}

TEST_CASE("flow::Duel C1 上级召唤:祭品数量与解放")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[0].insert(config.decks[0].end(), 20, tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto split_hand = [&]() -> std::pair<std::vector<state::reference_slot_type>, std::vector<state::reference_slot_type>>
	{
		std::vector<state::reference_slot_type> lows{};
		std::vector<state::reference_slot_type> highs{};

		for (const auto card: hand_of(duel, domain::Player::FIRST))
		{
			if (card.get().code() == tribute_monster)
			{
				highs.push_back(card);
			}
			else
			{
				lows.push_back(card);
			}
		}

		return {lows, highs};
	};

	advance_to(duel, domain::Phase::MAIN_1);

	auto [lows, highs] = split_hand();
	REQUIRE(lows.size() >= 2);
	REQUIRE(highs.size() >= 1);

	const auto high = highs.front();
	const std::array<state::reference_slot_type, 2> tributes{lows[0], lows[1]};

	// 7星不能直接通常召唤
	CHECK(duel.can_normal_summon(high, main_phase_column()).error().reason == domain::RejectReason::INVALID_TARGET);

	// 祭品还在手牌:上级召唤被拒
	CHECK(duel.can_tribute_summon(high, main_phase_column(), tributes).error().reason == domain::RejectReason::INVALID_TARGET);

	// 第1回合:召唤第1只祭品
	constexpr domain::FieldColumn place_c1{domain::FieldColumn::C1};
	REQUIRE(duel.normal_summon(lows[0], place_c1, false).has_value());

	// 过一手回到自己回合,召唤第2只祭品(每回合只有一次召唤权)
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::FieldColumn place_c2{domain::FieldColumn::C2};
	REQUIRE(duel.normal_summon(lows[1], place_c2, false).has_value());

	// 再过一手:祭品已就位,召唤权也是新的
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 2);

	// 祭品数量与重复都要拦住
	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};

	const std::array<state::reference_slot_type, 1> one_tribute{lows[0]};
	const std::array<state::reference_slot_type, 2> duplicated{lows[0], lows[0]};

	CHECK(duel.can_tribute_summon(high, free_placement, one_tribute).error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(duel.can_tribute_summon(high, free_placement, duplicated).error().reason == domain::RejectReason::INVALID_TARGET);
	REQUIRE(duel.can_tribute_summon(high, free_placement, std::span{tributes}).has_value());

	// 目录:7星只给出"两只祭品"的组合,且每条都与判定一致
	{
		constexpr std::array kinds{flow::CatalogAction::NORMAL_SUMMON, flow::CatalogAction::SET_SUMMON};

		auto combo_entries = 0uz;

		const auto tally = [&](const flow::CatalogEntry& entry, const flow::Handle card_tag, const domain::FieldColumn column, const std::vector<flow::Handle>& tribute_tags) -> void
		{
			const auto card = duel.handles().resolve(card_tag);
			REQUIRE(card.has_value());

			if (tribute_tags.empty())
			{
				CHECK(duel.can_normal_summon(*card, column).has_value() == entry.available);
				return;
			}

			std::vector<state::reference_slot_type> picked{};
			picked.reserve(tribute_tags.size());

			for (const auto tribute_tag: tribute_tags)
			{
				const auto tribute = duel.handles().resolve(tribute_tag);
				REQUIRE(tribute.has_value());
				picked.push_back(*tribute);
			}

			CHECK(duel.can_tribute_summon(*card, column, std::span{picked}).has_value() == entry.available);

			if (tribute_tags.size() == 2)
			{
				combo_entries += 1;
			}
		};

		for (const auto kind: kinds)
		{
			for (const auto& entry: duel.expand(kind))
			{
				if (kind == flow::CatalogAction::SET_SUMMON)
				{
					const auto& summon = std::get<flow::SetSummonAction>(entry.action);
					tally(entry, summon.card, summon.column, summon.tributes);
				}
				else
				{
					const auto& summon = std::get<flow::NormalSummonAction>(entry.action);
					tally(entry, summon.card, summon.column, summon.tributes);
				}
			}
		}

		// 场上正好2只祭品 -> 每张上级怪兽只有 1 种组合 × 5 列 × 2 种落法
		const auto high_in_hand = std::ranges::count_if(
			hand_of(duel, domain::Player::FIRST),
			[](const state::reference_slot_type card) noexcept -> bool
			{
				return card.get().code() == tribute_monster;
			}
		);

		CHECK(high_in_hand >= 1);
		CHECK(combo_entries == high_in_hand * 10);
	}

	// 上级召唤:祭品进墓地,怪兽上场
	const auto high_handle = duel.handles().handle_of(high);
	REQUIRE(high_handle.has_value());

	REQUIRE(duel.tribute_summon(high, free_placement, false, std::span{tributes}).has_value());

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	const auto summoned = duel.handles().resolve(*high_handle);
	REQUIRE(summoned.has_value());

	const auto& record = summoned->get().summon_record();
	CHECK(record.method == domain::SummonMethod::TRIBUTE);
	CHECK(record.materials.size() == 2);

	// 召唤权已用掉
	const auto remaining = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!remaining.empty());
	CHECK(duel.can_normal_summon(remaining.front(), main_phase_column()).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 召唤形式:原本等级与脚本例外")
{
	const Fixture fixture{};
	TestSelector selector{};

	// 7星但"自己场上没有怪兽时可不作解放召唤"
	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, no_tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() >= 2);

	// 空场:默认形式(2只祭品) + 脚本形式(0只祭品)
	{
		const auto modes = duel.normal_summon_requirements(hand.front());
		REQUIRE(modes.size() == 2);
		CHECK(std::ranges::any_of(modes, [](const flow::Duel::NormalSummonRequirement& mode) noexcept -> bool { return mode.tributes == 2; }));
		CHECK(std::ranges::any_of(modes, [](const flow::Duel::NormalSummonRequirement& mode) noexcept -> bool { return mode.tributes == 0; }));

		REQUIRE(duel.can_normal_summon(hand.front(), main_phase_column()).has_value());
	}

	// 召唤成功后场上有了怪兽,脚本形式失效,只剩"2只祭品"
	REQUIRE(duel.normal_summon(hand.front(), main_phase_column(), false).has_value());

	{
		const auto modes = duel.normal_summon_requirements(hand[1]);
		REQUIRE(modes.size() == 1);
		CHECK(modes.front().tributes == 2);
	}

	// 下一回合(召唤权刷新、场上仍有怪兽):脚本形式不成立,不能直接通常召唤
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);

	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	CHECK(duel.can_normal_summon(hand[1], free_placement).error().reason == domain::RejectReason::INVALID_TARGET);
}

TEST_CASE("flow::Duel 召唤形式:对方场上的祭品")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[0].insert(config.decks[0].end(), 20, external_tribute_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto split_hand = [&](const domain::Player player, const domain::CardCode wanted) -> std::vector<state::reference_slot_type>
	{
		std::vector<state::reference_slot_type> result{};

		for (const auto card: hand_of(duel, player))
		{
			if (card.get().code() == wanted)
			{
				result.push_back(card);
			}
		}

		return result;
	};

	advance_to(duel, domain::Phase::MAIN_1);

	const auto own_lows = split_hand(domain::Player::FIRST, plain_monster);
	const auto own_highs = split_hand(domain::Player::FIRST, external_tribute_monster);
	REQUIRE(own_lows.size() >= 1);
	REQUIRE(own_highs.size() >= 1);

	// 自己回合1:召唤1只普通怪兽
	constexpr domain::FieldColumn place_c1{domain::FieldColumn::C1};
	REQUIRE(duel.normal_summon(own_lows.front(), place_c1, false).has_value());

	// 对手回合:也召唤1只
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(!opponent_hand.empty());
	REQUIRE(duel.normal_summon(opponent_hand.front(), place_c1, false).has_value());

	// 回到自己回合
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	const auto own_monster = field_of(duel, domain::Player::FIRST).front();
	const auto enemy_monster = field_of(duel, domain::Player::SECOND).front();
	const auto high = own_highs.front();

	// 自己场上的普通怪兽:只有"自己场上"这一种来源
	{
		const auto modes = duel.normal_summon_requirements(own_lows.front());
		REQUIRE(modes.size() == 1);
		CHECK_FALSE(modes.front().sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD));
	}

	// 声明了对方场景的卡:要求数量不变(仍按原本等级 2 只),但来源被拓宽
	{
		const auto modes = duel.normal_summon_requirements(high);
		REQUIRE(modes.size() == 1);
		CHECK(modes.front().tributes == 2);
		CHECK(modes.front().sources.contains(domain::SummonMaterialSource::FIELD));
		CHECK(modes.front().sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD));
	}

	// 自己1只 + 对方1只:只有声明了对方场景的形式能接受
	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	const std::array<state::reference_slot_type, 2> mixed{own_monster, enemy_monster};

	REQUIRE(duel.can_tribute_summon(high, free_placement, std::span{mixed}).has_value());

	// 只用对方的1只不够数量
	const std::array<state::reference_slot_type, 1> enemy_only{enemy_monster};
	CHECK(duel.can_tribute_summon(high, free_placement, std::span{enemy_only}).error().reason == domain::RejectReason::INVALID_TARGET);

	// 真的能召唤:自己的和对方的祭品都进墓地
	REQUIRE(duel.tribute_summon(high, free_placement, false, std::span{mixed}).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::MONSTER) == 0);
}

TEST_CASE("flow::Duel 发动区域受脚本限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, zone_locked_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	// 效果只能在魔陷区发动,现在是怪兽区
	constexpr dsl::EffectRef effect{.code = zone_locked_monster, .index = 0};
	CHECK(duel.can_activate(source, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
	CHECK_FALSE(duel.activate(source, effect).has_value());

	// 目录里也不给出这一条
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	CHECK(std::ranges::none_of(activations, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));
}

TEST_CASE("flow::Duel 合法动作目录与判定一致")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 抽卡阶段:只能推进
	{
		const auto actions = duel.catalog();
		REQUIRE(actions.size() == 1);
		CHECK(actions.front() == flow::CatalogAction::ADVANCE_PHASE);

		const auto phases = duel.expand(flow::CatalogAction::ADVANCE_PHASE);
		REQUIRE(phases.size() == 1);
		CHECK(phases.front().available);
	}

	advance_to(duel, domain::Phase::MAIN_1);

	// 主阶段:推进 + 通常召唤/盖放 + 反转召唤 + 变更表示 + 发动 + 盖放魔陷
	{
		const auto actions = duel.catalog();
		REQUIRE(actions.size() == 7);
		CHECK(actions[1] == flow::CatalogAction::NORMAL_SUMMON);
		CHECK(actions[2] == flow::CatalogAction::SET_SUMMON);
		CHECK(actions[3] == flow::CatalogAction::FLIP_SUMMON);
		CHECK(actions[4] == flow::CatalogAction::CHANGE_POSITION);
		CHECK(actions[5] == flow::CatalogAction::ACTIVATE);
		CHECK(actions[6] == flow::CatalogAction::SET_SPELL_TRAP);
	}

	// 通常召唤与里侧盖放:各 5张手牌 × 5列,空场全部可用
	{
		constexpr std::array kinds{flow::CatalogAction::NORMAL_SUMMON, flow::CatalogAction::SET_SUMMON};

		auto total = 0uz;
		for (const auto kind: kinds)
		{
			const auto summons = duel.expand(kind);
			REQUIRE(summons.size() == 25);

			const auto setting = kind == flow::CatalogAction::SET_SUMMON;

			for (const auto& entry: summons)
			{
				const auto handle = setting
					                    ? std::get<flow::SetSummonAction>(entry.action).card
					                    : std::get<flow::NormalSummonAction>(entry.action).card;
				const auto column = setting
					                    ? std::get<flow::SetSummonAction>(entry.action).column
					                    : std::get<flow::NormalSummonAction>(entry.action).column;

				const auto card = duel.handles().resolve(handle);
				REQUIRE(card.has_value());

				const auto check = duel.can_normal_summon(*card, column);
				const auto available = check.has_value();

				CAPTURE(std::to_underlying(card->get().code().value_or(domain::CardCode{0})));
				CHECK(available == entry.available);

				if (available)
				{
					total += 1;
				}
				else if (!entry.available)
				{
					REQUIRE(entry.reason.has_value());
					CHECK(entry.reason == check.error().reason);
				}
			}
		}

		CHECK(total == 50);
	}

	// 手牌里的怪兽没有可主动发动的效果
	CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());

	// 召唤之后:同一批候选全部变成"已通常召唤"
	{
		const auto summoned = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

		constexpr std::array kinds{flow::CatalogAction::NORMAL_SUMMON, flow::CatalogAction::SET_SUMMON};

		for (const auto kind: kinds)
		{
			const auto after = duel.expand(kind);
			REQUIRE(after.size() == 20);
			CHECK(std::ranges::none_of(after, [](const flow::CatalogEntry& entry) noexcept -> bool { return entry.available; }));
		}
	}

	// 战斗阶段:只有直接攻击(对方空场)
	// - 先手第1回合没有战斗阶段,过两手再回到自己回合
	{
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		CHECK(duel.turn().turn_player() == domain::Player::FIRST);

		advance_to(duel, domain::Phase::BATTLE);

		const auto actions = duel.catalog();
		CHECK(std::ranges::find(actions, flow::CatalogAction::DECLARE_ATTACK) != actions.end());

		const auto attacks = duel.expand(flow::CatalogAction::DECLARE_ATTACK);
		REQUIRE(attacks.size() == 1);
		CHECK(attacks.front().available);

		const auto& attack = std::get<flow::DeclareAttackAction>(attacks.front().action);
		CHECK_FALSE(attack.target.has_value());
	}
}

TEST_CASE("flow::Duel 连锁:对手用反击陷阱无效发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {counter_trap, counter_trap, counter_trap};
	config.decks[1] = {ignition_monster, ignition_monster, ignition_monster};
	config.hand_size = 1;
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:盖一张反击陷阱,结束回合
	advance_to(duel, domain::Phase::MAIN_1);

	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤怪兽并发动启动效果(1速)
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	// 要求已有上一环的反击陷阱不能在空链上发动
	CHECK(std::ranges::all_of(selector.chain_windows, [](const auto& choices) noexcept -> bool { return choices.empty(); }));
	selector.chain_windows.clear();
	selector.chain_lengths.clear();

	const auto hand_before = hand_of(duel, domain::Player::SECOND).size();

	// 对手(先手)选择用反击陷阱连锁
	selector.chain_accepts = 1;

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.activate(monster, effect).has_value());

	// 连锁窗口:先给对手(先手),候选里只有那张反击陷阱
	REQUIRE(!selector.chain_windows.empty());
	REQUIRE(selector.chain_windows.front().size() == 1);
	REQUIRE(selector.chain_lengths.size() == 3);
	CHECK(selector.chain_lengths[0] == 1);
	CHECK(selector.chain_lengths[1] == 2);
	CHECK(selector.chain_lengths[2] == 2);
	CHECK(selector.chain_windows.back().empty());

	// 逆序结算:反击陷阱先把启动效果的发动无效并破坏,抽卡不生效
	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == hand_before);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 激流葬只在本次召唤成功的响应窗口出现")
{
	constexpr domain::CardCode torrential{53582587};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{torrential, trigger_monster, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, torrential);
	config.hand_size = 1;
	auto code = trigger_monster;
	auto respond = true;
	SUBCASE("连锁召唤成功时发动的怪兽效果") {}
	SUBCASE("放过诱发链后不能再次响应同一次召唤")
	{
		respond = false;
	}
	SUBCASE("没有诱发效果时从空链发动")
	{
		code = plain_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::SECOND).front();
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = respond ? 1 : 0;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	const auto offered = [](const auto& choices) noexcept -> bool
	{
		return !choices.empty();
	};
	REQUIRE(std::ranges::count_if(selector.chain_windows, offered) == 1);
	const auto found = std::ranges::find_if(selector.chain_windows, offered);
	REQUIRE(found->size() == 1);
	CHECK(found->front().source == trap);
	CHECK(found->front().effect.code == torrential);
	CHECK(selector.chain_lengths[found - selector.chain_windows.begin()] == (code == trigger_monster ? 1 : 0));
	CHECK(state::zone_of(trap) == (respond ? domain::Zone::GRAVEYARD : domain::Zone::SPELL_TRAP));
	CHECK(state::zone_of(monster) == (respond ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
	CHECK(hand_of(duel, domain::Player::SECOND).size() == (code == trigger_monster ? 2 : 1));
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 C1 上级召唤结果确定后处理祭品自身的送墓诱发")
{
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{self_loop_monster, external_tribute_monster, plain_monster, judgment, summon_negate_trap});
	REQUIRE(cards.has_value());
	auto response = judgment;
	auto setting = false;
	auto negate = false;
	SUBCASE("召唤成功") {}
	SUBCASE("解放后盖放")
	{
		setting = true;
	}
	SUBCASE("神之宣告无效并破坏")
	{
		negate = true;
	}
	SUBCASE("只无效召唤")
	{
		negate = true;
		response = summon_negate_trap;
	}
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = {self_loop_monster, self_loop_monster, external_tribute_monster, external_tribute_monster};
	config.decks[1] = {plain_monster, plain_monster, response, response};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto tribute = std::ranges::find(hand, self_loop_monster, code);
	const auto high = std::ranges::find(hand, external_tribute_monster, code);
	REQUIRE(tribute != hand.end());
	REQUIRE(high != hand.end());
	REQUIRE(duel.normal_summon(*tribute, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto other = hand_of(duel, domain::Player::SECOND);
	const auto monster = std::ranges::find(other, plain_monster, code);
	const auto trap = std::ranges::find(other, response, code);
	REQUIRE(monster != other.end());
	REQUIRE(trap != other.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = negate ? 1 : 0;
	REQUIRE(duel.tribute_summon(*high, domain::FieldColumn::C2, setting, std::array{*tribute, *monster}).has_value());
	if (!setting)
	{
		REQUIRE(!selector.chain_windows.empty());
		REQUIRE(selector.chain_windows.front().size() == 1);
		CHECK(selector.chain_windows.front().front().source == *trap);
		CHECK(selector.chain_lengths.front() == 0);
	}
	CHECK(std::ranges::count_if(selector.chain_windows, [](const auto& choices) noexcept -> bool { return !choices.empty(); }) == (setting ? 0 : 1));
	CHECK(duel.snapshot().normal_summoned);
	CHECK(state::zone_of(*monster) == domain::Zone::GRAVEYARD);
	CHECK(monster->get().move_provenance().reason.contains(domain::Reason::RELEASE));
	CHECK(life_of(duel, domain::Player::SECOND) == (negate && response == judgment ? 4000 : 8000));
	if (negate)
	{
		const auto reason = high->get().move_provenance().reason;
		CHECK(reason.contains(domain::Reason::RULE) == (response == summon_negate_trap));
		CHECK(reason.contains(domain::Reason::DESTROY) == (response == judgment));
	}
	else
	{
		CHECK(state::is_face_down(*high) == setting);
	}
	CHECK(state::zone_of(*high) == (negate ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
	CHECK(state::zone_of(*tribute) == domain::Zone::MONSTER);
	CHECK(life_of(duel, domain::Player::FIRST) == 9000);
}

TEST_CASE("flow::Duel B1 以同一次伤害的玩家和数值检查对象、支付和结算")
{
	constexpr domain::CardCode damages{70500042};
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage_watcher, damages, response});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	SUBCASE("只有玩家一的场上有对象") {}
	SUBCASE("只有玩家二的场上有对象")
	{
		config.first = domain::Player::SECOND;
	}
	const auto defender = config.first;
	const auto caster = domain::opponent_of(defender);
	config.decks[std::to_underlying(defender)] = {damage_watcher, damage_watcher, response, response};
	config.decks[std::to_underlying(caster)] = make_deck(5, damages);
	config.hand_size = 3;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, defender);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto monster = std::ranges::find(hand, damage_watcher, code);
	const auto trap = std::ranges::find(hand, response, code);
	REQUIRE(monster != hand.end());
	REQUIRE(trap != hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	CHECK_FALSE(duel.can_activate(*monster, {.code = damage_watcher, .index = 0}).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 一次处理让双方各受1000伤害。只有先手场上有可选对象,第三个效果要求300伤害
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	const auto spell = hand_of(duel, caster).front();
	REQUIRE(duel.activate(spell, {.code = damages, .index = 0}).has_value());
	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 2);
	CHECK(found->front().effect.index == 0);
	CHECK(found->back().effect.index == 1);
	CHECK(selector.calls == 1);
	CHECK(life_of(duel, defender) == 6000);
	CHECK(life_of(duel, caster) == 8000);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 召唤诱发抽卡后,下一轮响应看到抽卡事件")
{
	constexpr domain::CardCode watcher{70500041};
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{watcher, trigger_monster, response});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = {watcher, response};
	config.decks[1] = make_deck(5, trigger_monster);
	config.hand_size = 2;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);
	const auto monster = hand.front().get().code() == watcher ? hand.front() : hand.back();
	const auto trap = hand.front().get().code() == response ? hand.front() : hand.back();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 通常抽卡已处理完。只观察召唤成功引发的两轮诱发链
	const auto before = life_of(duel, domain::Player::SECOND);
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::SECOND).front(), main_phase_column(), false).has_value());
	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 1);
	CHECK(found->front().effect.index == 3);
	CHECK(life_of(duel, domain::Player::SECOND) == before + 11 + 200);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 没有抽卡诱发效果时也可直接响应本次抽卡")
{
	constexpr domain::CardCode response{70500051};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, plain_spell, trigger_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = {response};
	config.hand_size = 1;
	auto code = plain_spell;
	bool normal_draw = false;
	SUBCASE("通常抽卡")
	{
		normal_draw = true;
	}
	SUBCASE("主动发动魔法抽卡") {}
	SUBCASE("召唤成功的诱发链抽卡")
	{
		code = trigger_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	if (!normal_draw)
	{
		// 放过通常抽卡,只响应主要阶段这次效果抽卡
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}

	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = 1;
	if (normal_draw)
	{
		REQUIRE(duel.advance_phase().has_value());
	}
	else
	{
		const auto card = hand_of(duel, domain::Player::SECOND).front();
		if (code == trigger_monster)
		{
			REQUIRE(duel.normal_summon(card, main_phase_column(), false).has_value());
		}
		else
		{
			REQUIRE(duel.activate(card, {.code = code, .index = 0}).has_value());
		}
	}

	const auto found = std::ranges::find_if(selector.chain_windows,
	                                        [](const auto& choices) noexcept -> bool
	                                        {
		                                        return !choices.empty();
	                                        });
	REQUIRE(found != selector.chain_windows.end());
	REQUIRE(found->size() == 1);
	CHECK(found->front().effect.index == 3);
	CHECK(selector.chain_lengths[found - selector.chain_windows.begin()] == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == 8200);
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel B1 无效效果并破坏只处理仍关联的来源卡")
{
	constexpr domain::CardCode response{70500055};
	constexpr domain::CardCode protected_spell{70500054};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, protected_spell, quick_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, response);
	config.hand_size = 1;
	auto code = quick_spell;
	SUBCASE("速攻魔法被破坏,不抽卡也不再因规则送墓") {}
	SUBCASE("支付代价时来源卡回到牌组,无效效果但不破坏")
	{
		code = protected_spell;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	const auto before = duel.hash();
	const auto invalid = duel.activate(source, {.code = code == quick_spell ? protected_spell : quick_spell, .index = 0});
	REQUIRE_FALSE(invalid.has_value());
	CHECK(invalid.error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(duel.hash() == before);
	if (code == protected_spell)
	{
		REQUIRE(duel.activate(source, {.code = code, .index = 0}).has_value());
	}
	const auto life = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	const dsl::EffectRef effect{.code = code, .index = static_cast<dsl::EffectRef::index_type>(code == protected_spell ? 2 : 0)};
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(source) == (code == protected_spell ? domain::Zone::DECK : domain::Zone::GRAVEYARD));
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::DESTROY) == (code == quick_spell));
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 1);
	CHECK(life_of(duel, domain::Player::SECOND) == life);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel B1 神之宣告:只直接响应魔陷卡片发动,保护发动不阻止连锁")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode protected_spell{70500052};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, protected_spell, plain_field_spell, ignition_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(4, judgment);
	config.hand_size = 1;
	auto code = protected_spell;
	auto effect_only = false;
	SUBCASE("发动受保护的场地魔法") {}
	SUBCASE("普通场地魔法")
	{
		code = plain_field_spell;
	}
	SUBCASE("场地魔法的效果发动")
	{
		effect_only = true;
	}
	SUBCASE("怪兽的起动效果")
	{
		code = ignition_monster;
	}
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	if (code == ignition_monster)
	{
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	}
	if (effect_only)
	{
		REQUIRE(duel.activate(source, {.code = code, .index = 0}).has_value());
	}
	selector.chain_windows.clear();
	selector.chain_accepts = 1;
	const dsl::EffectRef effect{.code = code, .index = static_cast<std::uint8_t>(effect_only)};
	REQUIRE(duel.activate(source, effect).has_value());
	REQUIRE(!selector.chain_windows.empty());
	if (code == ignition_monster || effect_only)
	{
		CHECK(selector.chain_windows.front().empty());
		CHECK(life_of(duel, domain::Player::FIRST) == 8000);
		return;
	}
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().effect.index == 1);
	CHECK(life_of(duel, domain::Player::FIRST) == 4000);
	CHECK(state::zone_of(trap.get()) == domain::Zone::GRAVEYARD);
	if (code == plain_field_spell)
	{
		CHECK(state::zone_of(source.get()) == domain::Zone::GRAVEYARD);
		CHECK(source.get().move_provenance().reason.contains(domain::Reason::DESTROY));
		CHECK(hand_of(duel, domain::Player::SECOND).size() == 1);
		return;
	}
	CHECK(state::zone_of(source.get()) == domain::Zone::FIELD_SPELL);
	CHECK(life_of(duel, domain::Player::SECOND) == 8100);
	CHECK_FALSE(duel.can_activate(source, {.code = code, .index = 0}).has_value());
}

TEST_CASE("flow::Duel B4 神之宣告连锁雷破,保留弃牌代价并按剩余 LP 取整")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode break_trap{4178474};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, break_trap});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = make_deck(3, break_trap);
	config.life_points = 125;
	SUBCASE("125 LP 支付 62") {}
	SUBCASE("1 LP 支付后仍有 1 LP")
	{
		config.life_points = 1;
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	const auto counter = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.set_spell_trap(counter, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(hand.size() == 2);
	const auto trap = hand.front();
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.chain_windows.empty());

	// 第三回合抽卡后,雷破丢弃手牌并指定唯一的盖卡,被指定的神之宣告连锁
	selector.chain_accepts = 2;
	REQUIRE(duel.advance_phase().has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	REQUIRE(selector.chain_windows[0].size() == 1);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_lengths[0] == 0);
	CHECK(selector.chain_windows[0].front().source == trap);
	CHECK(selector.chain_windows[0].front().speed == domain::EffectSpeed::QUICK);
	CHECK(selector.chain_lengths[1] == 1);
	CHECK(selector.chain_windows[1].front().source == counter);
	CHECK(selector.chain_windows[1].front().effect.index == 1);
	CHECK(selector.chain_windows[1].front().speed == domain::EffectSpeed::COUNTER);
	CHECK(life_of(duel, domain::Player::FIRST) == (config.life_points == 125 ? 63 : 1));
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(state::zone_of(hand.back()) == domain::Zone::GRAVEYARD);
	CHECK(hand.back().get().move_provenance().reason.contains(domain::Reason::COST));
	CHECK(state::zone_of(trap) == domain::Zone::GRAVEYARD);
	CHECK(trap.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(state::zone_of(counter) == domain::Zone::GRAVEYARD);
	CHECK(counter.get().move_provenance().reason.contains(domain::Reason::RULE));
}

TEST_CASE("flow::Duel B4 神之宣告不能越过怪兽效果响应先前的魔法发动")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode negator{70500053};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, negator, damage_spell});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {negator, judgment};
	config.decks[1] = make_deck(3, damage_spell);
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto monster = hand.front().get().code() == negator ? hand.front() : hand.back();
	const auto trap = hand.front().get().code() == judgment ? hand.front() : hand.back();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = 1;
	const auto spell = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.activate(spell, {.code = damage_spell, .index = 0}).has_value());
	REQUIRE(selector.chain_windows.size() >= 3);
	REQUIRE(selector.chain_windows.front().size() == 2);
	CHECK(selector.chain_windows.front().front().source == monster);
	CHECK(selector.chain_windows.front().back().source == trap);
	CHECK(selector.chain_lengths[2] == 2);
	CHECK(std::ranges::none_of(selector.chain_windows[2], [trap](const auto& choice) noexcept -> bool { return choice.source == trap; }));
	CHECK(state::is_face_down(trap));
	CHECK(life_of(duel, config.first) == config.life_points);
}

TEST_CASE("flow::Duel B4 龙之灵庙只在发动被无效时撤回同名次数")
{
	constexpr domain::CardCode shrine{41620959};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode disable{70500055};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon, judgment, disable});
	REQUIRE(cards.has_value());
	auto response = judgment;
	SUBCASE("神之宣告无效发动") {}
	SUBCASE("仅无效效果")
	{
		response = disable;
	}
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(3, response);
	config.decks[1] = {shrine, shrine, shrine, dragon, dragon, dragon};
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr auto player = domain::Player::SECOND;
	// 固定后手的三张手牌为灵庙、牌组为青眼,不依赖洗牌顺序
	auto snapshot = duel.snapshot();
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (card.owner == player)
		{
			card.code = std::holds_alternative<domain::HandPlacement>(card.placement) ? shrine : dragon;
		}
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto spells = hand_of(duel, player);
	REQUIRE(spells.size() == 3);
	constexpr dsl::EffectRef effect{.code = shrine, .index = 0};
	selector.chain_accepts = 1;
	REQUIRE(duel.activate(spells.front(), effect).has_value());
	CHECK(spells.front().get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(zone_count(duel, player, domain::Zone::DECK) == 3);
	CHECK(duel.can_activate(spells.back(), effect).has_value() == (response == judgment));
	if (response == judgment)
	{
		REQUIRE(duel.activate(spells.back(), effect).has_value());
		CHECK(zone_count(duel, player, domain::Zone::DECK) == 1);
	}
}

TEST_CASE("flow::Duel 连锁:1速效果不能响应")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, ignition_monster);
	config.decks[1] = make_deck(20, ignition_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手第1回合直接结束
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手召唤一只1速启动效果的怪兽
	advance_to(duel, domain::Phase::MAIN_1);

	const auto opponent_monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(opponent_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手召唤并发动1速启动效果
	advance_to(duel, domain::Phase::MAIN_1);

	const auto my_monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(my_monster, main_phase_column(), false).has_value());
	selector.chain_windows.clear();

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};
	REQUIRE(duel.activate(my_monster, effect).has_value());

	// 双方的窗口都没有候选:1速不能连锁 1速
	REQUIRE(selector.chain_windows.size() == 2);
	CHECK(selector.chain_windows[0].empty());
	CHECK(selector.chain_windows[1].empty());

	// 连锁只有这一环,正常结算(抽 1)
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
}

TEST_CASE("flow::Duel 效果授予一次通常召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {grant_summon_spell, plain_monster, plain_monster};
	config.decks[1] = {plain_monster, plain_monster, plain_monster};
	config.hand_size = 3;
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 手牌里找到那张魔法
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell_it = std::ranges::find_if(hand,
	                                           [](const state::reference_slot_type card) noexcept -> bool
	                                           {
		                                           return card.get().code() == grant_summon_spell;
	                                           });
	REQUIRE(spell_it != hand.end());

	const auto spell = *spell_it;

	// 发动 → 结算 → 授予一次召唤 → 测试选择器接受
	constexpr dsl::EffectRef effect{.code = grant_summon_spell, .index = 0};
	REQUIRE(duel.activate(spell, effect).has_value());

	// 怪兽上场,魔法进墓,召唤权没被消耗
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(state::zone_of(spell.get()) == domain::Zone::GRAVEYARD);

	const auto remaining = hand_of(duel, domain::Player::FIRST);
	REQUIRE(remaining.size() == 1);

	constexpr domain::FieldColumn free_placement{domain::FieldColumn::C3};
	CHECK(duel.can_normal_summon(remaining.front(), free_placement).has_value());
}

TEST_CASE("flow::Duel 快照与恢复")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto summoned = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(summoned, main_phase_column(), false).has_value());

	const auto state_hash_before = duel.state().hash();

	const auto snapshot = duel.snapshot();
	const auto random_sequence_before = snapshot.random_sequence;
	const auto before = duel.projection(domain::Player::FIRST);

	// 恢复会重建实例:跨恢复必须用handle,不能持有旧引用
	const auto summoned_handle = duel.handles().handle_of(summoned);
	REQUIRE(summoned_handle.has_value());

	// 继续推进到下一回合,再恢复
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	REQUIRE(duel.restore(snapshot).has_value());

	// 全量状态指纹:比公共投影更强,任何字段没进快照都会在这里露出来
	CHECK(duel.state().hash() == state_hash_before);

	// 随机源也要原样回来
	CHECK(duel.snapshot().random_sequence == random_sequence_before);

	const auto after = duel.projection(domain::Player::FIRST);
	CHECK(after.hash == before.hash);
	CHECK(after.turn_player == before.turn_player);
	CHECK(after.phase == before.phase);

	// 状态也回来了
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);
	CHECK(duel.turn().phase() == domain::Phase::MAIN_1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);

	// 旧引用已失效,handle仍然有效且指向同一张(重建后的)实例
	const auto restored = duel.handles().resolve(*summoned_handle);
	REQUIRE(restored.has_value());
	CHECK(state::zone_of(restored->get()) == domain::Zone::MONSTER);
	CHECK(restored->get().code() == plain_monster);
}

TEST_CASE("flow::Duel 公共投影不包含手牌和里侧卡身份")
{
	Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	auto setup = duel.snapshot();
	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	REQUIRE(opponent_hand.size() >= 2);
	const auto private_hand = duel.handles().handle_of(opponent_hand[0]).value();
	const auto set_card = duel.handles().handle_of(opponent_hand[1]).value();
	setup.state.cards.at(set_card).placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(setup).has_value());

	const auto first_view = duel.projection(domain::Player::FIRST);
	const auto second_view = duel.projection(domain::Player::SECOND);
	CHECK(first_view.hash == second_view.hash);

	auto altered = duel.snapshot();
	altered.state.cards.at(private_hand).code = weak_defense_monster;
	altered.state.cards.at(set_card).code = weak_defense_monster;
	REQUIRE(duel.restore(altered).has_value());
	CHECK(duel.projection(domain::Player::FIRST).hash == first_view.hash);
	CHECK(duel.projection(domain::Player::SECOND).hash == second_view.hash);
}

TEST_CASE("flow::Duel 快照恢复后仍保留盖放当回合的限制")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_trap, plain_trap, plain_trap};
	config.decks[1] = {plain_monster, plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto trap = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = plain_trap, .index = 0};
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};

	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	REQUIRE(duel.can_activate(trap, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);

	const auto trap_handle = duel.handles().handle_of(trap);
	REQUIRE(trap_handle.has_value());

	const auto snapshot = duel.snapshot();

	// 换一回合再恢复:盖放回合必须随快照回来
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	REQUIRE(duel.restore(snapshot).has_value());

	const auto restored = duel.handles().resolve(*trap_handle);
	REQUIRE(restored.has_value());

	// 恢复后仍是"本回合盖放",所以依旧不能发动
	CHECK(duel.can_activate(*restored, effect).error().reason == domain::RejectReason::CANNOT_ACTIVATE);
}

TEST_CASE("flow::Duel 同一次效果伤害区分平局、单方胜出与未结束")
{
	constexpr domain::CardCode mutual_damage{70500042};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{mutual_damage, damage_spell});
	REQUIRE(cards.has_value());

	flow::DuelConfig config{};
	config.life_points = 1000;
	auto spell = mutual_damage;
	SUBCASE("双方同时归零") {}
	SUBCASE("仅对方归零")
	{
		spell = damage_spell;
	}
	SUBCASE("双方仍有生命值")
	{
		config.life_points = 2000;
	}

	config.decks[0] = make_deck(10, spell);
	config.decks[1] = make_deck(10, spell);
	const dsl::EffectRef effect{.code = spell, .index = 0};
	for (const auto first: {domain::Player::FIRST, domain::Player::SECOND})
	{
		TestSelector selector{};
		config.first = first;
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto before = duel.snapshot();
		const auto before_hash = duel.hash();
		REQUIRE(duel.activate(hand_of(duel, first).front(), effect).has_value());
		CHECK(life_of(duel, domain::opponent_of(first)) == config.life_points - 1000);
		CHECK(life_of(duel, first) == (spell == mutual_damage ? config.life_points - 1000 : config.life_points));

		const auto after = duel.snapshot();
		const auto after_hash = duel.hash();
		REQUIRE(duel.restore(before).has_value());
		CHECK_FALSE(duel.outcome().has_value());
		CHECK(duel.hash() == before_hash);
		CHECK(duel.can_advance_phase().has_value());
		REQUIRE(duel.restore(after).has_value());
		CHECK(duel.hash() == after_hash);
		if (config.life_points == 2000)
		{
			CHECK_FALSE(duel.outcome().has_value());
			CHECK(duel.advance_phase().has_value());
			continue;
		}

		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		if (spell == mutual_damage)
		{
			CHECK(duel.outcome()->is_draw());
			CHECK_FALSE(duel.outcome()->winner.has_value());
		}
		else
		{
			CHECK_FALSE(duel.outcome()->is_draw());
			CHECK(duel.outcome()->winner == first);
		}
		CHECK(duel.catalog().empty());
		CHECK(duel.expand(flow::CatalogAction::ACTIVATE).empty());
		const auto advance = duel.advance_phase();
		REQUIRE_FALSE(advance.has_value());
		CHECK(advance.error().reason == domain::RejectReason::DUEL_FINISHED);
		const auto activate = duel.activate(hand_of(duel, first).front(), effect);
		REQUIRE_FALSE(activate.has_value());
		CHECK(activate.error().reason == domain::RejectReason::DUEL_FINISHED);
		CHECK(duel.hash() == after_hash);
	}
}

TEST_CASE("flow::Duel 仅改变快照的胜负结果也会改变指纹")
{
	const Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	auto snapshot = duel.snapshot();
	const auto ongoing = duel.hash();
	snapshot.outcome = flow::Outcome{.winner = std::nullopt, .reason = domain::WinReason::LIFE_POINTS};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto draw = duel.hash();
	CHECK(draw != ongoing);
	snapshot.outcome->winner = domain::Player::FIRST;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto first = duel.hash();
	CHECK(first != draw);
	CHECK(first != ongoing);
	snapshot.outcome->winner = domain::Player::SECOND;
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() != draw);
	CHECK(duel.hash() != first);
	CHECK(duel.hash() != ongoing);
}

TEST_CASE("flow::Duel 响应伤害已决胜时停止后续处理")
{
	constexpr domain::CardCode damage_trap{70500043};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{damage_trap, damage_spell, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, damage_trap);
	SUBCASE("连锁二先决胜，连锁一不再造成伤害")
	{
		config.decks[1] = make_deck(10, damage_spell);
	}
	SUBCASE("攻击宣言时决胜，不再计算战斗伤害")
	{
		config.decks[1] = make_deck(10, plain_monster);
	}
	config.life_points = 1000;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, domain::Player::FIRST).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	if (config.decks[1].front() == damage_spell)
	{
		selector.chain_accepts = 1;
		constexpr dsl::EffectRef effect{.code = damage_spell, .index = 0};
		REQUIRE(duel.activate(source, effect).has_value());
	}
	else
	{
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
		advance_to(duel, domain::Phase::BATTLE);
		selector.chain_accepts = 1;
		REQUIRE(duel.declare_direct_attack(source).has_value());
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == 0);
	CHECK(life_of(duel, domain::Player::FIRST) == 1000);
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == domain::Player::FIRST);
	CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel 快照恢复清除已产生的胜负")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	// 一次直接攻击就能打死,便于制造胜负
	config.life_points = 500;
	config.seed = 5;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	// 先手回合不能攻击:过两回合回到自己
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	const auto snapshot = duel.snapshot();
	REQUIRE_FALSE(duel.outcome().has_value());

	REQUIRE(duel.declare_direct_attack(attacker).has_value());
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->winner == domain::Player::FIRST);
	CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
	CHECK(life_of(duel, domain::Player::SECOND) <= 0);

	// 恢复到"攻击之前":胜负必须一起退回去,否则对局被救活
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(life_of(duel, domain::Player::SECOND) == 500);
}

TEST_CASE("flow::Duel B1 战破抗性在伤害计算时同时判定,不抵消伤害")
{
	constexpr domain::CardCode protector{70500056};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{protector, plain_monster, weak_defense_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	auto code = plain_monster;
	bool protected_defender = false;
	SUBCASE("同攻时提供抗性的守方被战破,攻方留场") {}
	SUBCASE("低攻撞高攻时只受伤,没有战破事件")
	{
		code = weak_defense_monster;
	}
	SUBCASE("高攻攻击低攻时守方受伤但不战破")
	{
		code = weak_defense_monster;
		protected_defender = true;
	}
	config.decks[0] = {protected_defender ? code : protector};
	config.decks[1] = make_deck(2, protected_defender ? protector : code);
	config.hand_size = 1;
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(defender, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());
	CHECK(state::is_monster_zone(attacker));
	CHECK(life_of(duel, domain::Player::FIRST) == (protected_defender ? 7500 : 8000));
	if (code == plain_monster)
	{
		CHECK(life_of(duel, domain::Player::SECOND) == 8000);
		CHECK(state::zone_of(defender) == domain::Zone::GRAVEYARD);
		const auto& reason = defender.get().move_provenance().reason;
		CHECK(reason.contains(domain::Reason::BATTLE));
		CHECK(reason.contains(domain::Reason::BATTLE_DESTROY));
		CHECK_FALSE(reason.contains(domain::Reason::DESTROY));
	}
	else
	{
		CHECK(life_of(duel, domain::Player::SECOND) == (protected_defender ? 8000 : 7500));
		CHECK(state::is_monster_zone(defender));
	}
}

TEST_CASE("flow::Duel D3 巨大老鼠在伤害步骤结束时由原持有者选发")
{
	constexpr domain::CardCode rat{97017120};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode watcher{70500063};
	constexpr domain::CardCode restricted{70500064};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{rat, dragon, stone, watcher, restricted, tribute_monster});
	REQUIRE(cards.has_value());

	class RatSelector final : public TestSelector
	{
	public:
		bool decline{};
		std::vector<domain::Player> offered{};
		std::vector<domain::Player> selected{};
		std::vector<domain::Player> summoned{};
		std::size_t end_triggers{};

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			CHECK(decision.candidates.size() == 1);
			for (const auto& choice: decision.candidates)
			{
				const auto card = choice.source.card;
				if (decision.optional)
				{
					CHECK(card.get().code() == domain::CardCode{97017120});
					CHECK(choice.window.source == dsl::TriggerSource{domain::EventCode::BATTLE_DESTROYED});
					CHECK(choice.window.payload.sole_card() == &card.get());
					CHECK(state::zone_of(card) == domain::Zone::GRAVEYARD);
					CHECK(card.get().owner() == decision.player);
					offered.push_back(decision.player);
				}
				else if (choice.window.source == dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS})
				{
					CHECK(choice.window.payload.sole_card() == &card.get());
					CHECK(domain::is_face_up_attack(card.get().placement()));
					summoned.push_back(decision.player);
				}
				else
				{
					CHECK(choice.window.source == dsl::TriggerSource{dsl::PeriodRef{domain::DamageStep::END}});
					CHECK(offered.empty());
					end_triggers += 1;
				}
			}
			if (decision.optional && decline)
			{
				return {};
			}
			return TestSelector::choose_triggers(decision);
		}

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			CHECK(decision.min == 1);
			CHECK(decision.max == 1);
			CHECK(decision.candidates.size() == 2);
			selected.push_back(decision.player);
			execution::Group result{};
			for (const auto card: decision.candidates)
			{
				CHECK(state::zone_of(card) == domain::Zone::DECK);
				CHECK(card.get().owner() == decision.player);
				if (card.get().code() == domain::CardCode{70500063})
				{
					result.push_back(card);
				}
				else
				{
					CHECK(card.get().code() == domain::CardCode{97017120});
				}
			}
			return result;
		}
	};

	RatSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 5;
	config.decks[0] = make_deck(11, dragon);
	config.decks[1] = make_deck(11, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);
	auto snapshot = duel.snapshot();
	const auto place = [&](const domain::Player player, const std::size_t index, const domain::CardCode code) -> flow::Handle
	{
		const auto handle = *duel.handles().handle_of(hand_of(duel, player)[index]);
		auto& card = snapshot.state.cards.at(handle);
		card.code = code;
		card.placement = domain::MonsterPlacement{.column = domain::field_columns[index], .position = domain::Position::FACE_UP_ATTACK};
		return handle;
	};
	// 在第二回合战斗阶段预置双方场面,以下所有场景都从实际攻击宣言开始
	const auto attacker = place(second, 0, dragon);
	const auto defender = place(first, 0, rat);
	for (const auto& board: snapshot.state.player_boards)
	{
		const auto& deck = board.deck_zones;
		REQUIRE(deck.size() >= 5);
		snapshot.state.cards.at(deck[0]).code = watcher;
		snapshot.state.cards.at(deck[1]).code = rat;
		snapshot.state.cards.at(deck[2]).code = restricted;
		snapshot.state.cards.at(deck[3]).code = stone;
		snapshot.state.cards.at(deck[4]).code = tribute_monster;
	}
	std::vector<domain::Player> offers{first};
	std::vector<domain::Player> resolutions{first};
	bool end_trigger = false;
	SUBCASE("卡组里同名卡和攻击力恰为1500的地属性怪兽可选") {}
	SUBCASE("放过后不选卡")
	{
		selector.decline = true;
		resolutions.clear();
	}
	SUBCASE("只有属性、攻击力或苏生限制不符的怪兽时不询问")
	{
		const auto& deck = snapshot.state.player_boards[0].deck_zones;
		snapshot.state.cards.at(deck[0]).code = dragon;
		snapshot.state.cards.at(deck[1]).code = dragon;
		offers.clear();
		resolutions.clear();
	}
	SUBCASE("场上和墓地的其他老鼠均不触发")
	{
		snapshot.state.cards.at(defender).code = tribute_monster;
		place(first, 1, rat);
		const auto previous = *duel.handles().handle_of(hand_of(duel, first)[2]);
		snapshot.state.cards.at(previous).code = rat;
		snapshot.state.cards.at(previous).placement = domain::GraveyardPlacement{};
		offers.clear();
		resolutions.clear();
	}
	SUBCASE("同攻互破按回合玩家优先入链,逆序选卡")
	{
		snapshot.state.cards.at(attacker).code = rat;
		offers = {second, first};
		resolutions = {first, second};
	}
	SUBCASE("控制权改变后回到原持有者墓地")
	{
		snapshot.state.cards.at(defender).owner = second;
		offers = {second};
		resolutions = {second};
		SUBCASE("由原持有者发动") {}
		SUBCASE("原持有者满场时不询问")
		{
			for (std::size_t index = 1; index < domain::field_columns.size(); ++index)
			{
				place(second, index, dragon);
			}
			offers.clear();
			resolutions.clear();
		}
	}
	SUBCASE("伤害步骤结束时的必发和战破选发在同一条链")
	{
		place(second, 1, watcher);
		end_trigger = true;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(duel.declare_attack(*duel.handles().resolve(attacker), *duel.handles().resolve(defender)).has_value());
	CHECK(state::zone_of(*duel.handles().resolve(defender)) == domain::Zone::GRAVEYARD);
	CHECK(selector.offered == offers);
	CHECK(selector.selected == resolutions);
	CHECK(selector.end_triggers == (end_trigger ? 1 : 0));
	CHECK(std::ranges::is_permutation(selector.summoned, resolutions));
	const auto links = resolutions.size() + (end_trigger ? 1 : 0);
	if (links == 0)
	{
		CHECK(selector.chain_lengths.empty());
	}
	else
	{
		REQUIRE_FALSE(selector.chain_lengths.empty());
		CHECK(selector.chain_lengths.front() == links);
	}
}

TEST_CASE("flow::Duel 战斗:守备被战破不产生战斗伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, plain_monster};
	config.decks[1] = {weak_defense_monster, weak_defense_monster};
	config.hand_size = 1;
	config.seed = 11;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 1000 攻;后手:里侧守备盖一只 500/200
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, true).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手进入战斗阶段:攻击那只盖放的守备怪兽
	advance_to(duel, domain::Phase::BATTLE);
	const auto handle = duel.handles().handle_of(attacker);
	REQUIRE(handle.has_value());

	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 守备战破:对手不扣血,里侧守备在伤害计算前翻面
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
}

TEST_CASE("flow::Duel 战斗:攻击力低于守备力时攻击方受差值伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {weak_defense_monster, weak_defense_monster};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 13;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, true).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 500 攻打 1000 守:双方都不破坏,攻击方受差值战斗伤害(1000 - 500)
	CHECK(life_of(duel, domain::Player::FIRST) == 7500);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::MONSTER) == 1);
}

TEST_CASE("flow::Duel 战斗:召唤当回合可以攻击")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto first = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(first, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 第三回合:召唤后立刻进战斗阶段,当回合召唤的怪兽可以攻击
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(second, domain::FieldColumn::C2, false).has_value());

	advance_to(duel, domain::Phase::BATTLE);

	CHECK(duel.can_declare_direct_attack(second).has_value());
	REQUIRE(duel.declare_direct_attack(second).has_value());
	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
}

TEST_CASE("flow::Duel 准备阶段开启时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, standby_draw_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 19;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 抽牌阶段的抽卡已经结算完,这里只观察"进入准备阶段"这一次触发
	const auto deck_before = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);

	advance_to(duel, domain::Phase::STANDBY);

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == deck_before - 1);
}

TEST_CASE("flow::Duel C1 盖放怪兽不触发召唤成功时")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, trigger_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!hand.empty());

	const auto hand_before = hand.size();
	const auto set_card = hand.front();

	REQUIRE(duel.normal_summon(set_card, domain::FieldColumn::C1, true).has_value());

	// 里侧出场是"盖放":不触发这张卡的"召唤成功时抽1"
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before - 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 35);
	CHECK(state::zone_of(set_card.get()) == domain::Zone::MONSTER);
	CHECK(state::is_face_down(set_card.get()));
}

TEST_CASE("flow::Duel 伤害计算时开启时点")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, damage_step_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();
	const auto deck_before = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);

	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 伤害计算时触发一次抽卡
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == deck_before - 1);
}

TEST_CASE("flow::Duel 变更表示形式")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 37;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());

	// 本回合召唤的怪兽不能变更表示形式
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 下个自己的回合:攻击 → 守备
	REQUIRE(duel.change_position(monster, domain::Position::FACE_UP_DEFENSE).has_value());
	CHECK(state::is_face_up_defense(monster.get()));

	// 同一回合只能变更一次
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_ATTACK).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	// 目录里能看到这条
	const auto entries = duel.expand(flow::CatalogAction::CHANGE_POSITION);
	REQUIRE(!entries.empty());
}

TEST_CASE("flow::Duel 反转召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, plain_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, domain::FieldColumn::C1, true).has_value());

	// 本回合盖放的不能反转召唤
	CHECK(duel.can_flip_summon(monster).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	// 反转召唤:里侧守备 → 表侧攻击(同时是"反转"与"反转召唤")
	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(state::is_face_up_attack(monster.get()));
	CHECK(monster.get().flipped());
	CHECK(monster.get().flip_summoned());
	CHECK(monster.get().properly_summoned());

	// 反转召唤的当回合不能再变更表示形式
	CHECK(duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Battle 步骤机")
{
	flow::Battle battle{};

	CHECK(battle.battle_step() == domain::BattleStep::START);
	CHECK_FALSE(battle.is_in_damage_step());

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.battle_step() == domain::BattleStep::BATTLE);

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.is_in_damage_step());
	CHECK(battle.damage_step() == domain::DamageStep::START);

	// 伤害步骤 5 段,走完不再前进
	auto damage_steps = 1uz;
	while (battle.advance_damage_step())
	{
		damage_steps += 1;
	}
	CHECK(damage_steps == 5);
	CHECK(battle.damage_step() == domain::DamageStep::END);

	REQUIRE(battle.advance_battle_step());
	CHECK(battle.battle_step() == domain::BattleStep::END);
	CHECK_FALSE(battle.advance_battle_step());

	battle = {};
	CHECK(battle.battle_step() == domain::BattleStep::START);
	CHECK_FALSE(battle.is_in_damage_step());
}

TEST_CASE("flow::Priority 连续放弃")
{
	// 发起者先持有优先权;双方连续放弃才关闭
	flow::Priority priority{domain::Player::FIRST};

	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.holder_player() == domain::Player::FIRST);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder() == flow::Priority::Role::RESPONDER);
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.both_passed());

	// 发起者发动:对方接手成为新的发起者,角色重新锚定
	priority.transfer();
	CHECK(priority.holder() == flow::Priority::Role::INITIATOR);
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder_player() == domain::Player::FIRST);
	CHECK_FALSE(priority.both_passed());

	priority.pass();
	CHECK(priority.holder_player() == domain::Player::SECOND);
	CHECK(priority.both_passed());

	// 起点不是回合玩家也一样
	flow::Priority response{domain::Player::SECOND};

	response.pass();
	CHECK_FALSE(response.both_passed());

	response.pass();
	CHECK(response.both_passed());
}

TEST_CASE("flow::Duel 响应窗口:攻击宣言时对方发动盖放的陷阱")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {plain_monster, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap, plain_trap};
	config.decks[1] = make_deck(10, plain_monster);
	config.hand_size = 5;
	config.seed = 71;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto trap = std::ranges::find_if(first_hand,
	                                       [](const state::reference_slot_type card) noexcept -> bool
	                                       {
		                                       return card.get().code() == plain_trap;
	                                       });
	REQUIRE(trap != first_hand.end());

	// 先手:只盖 1 张陷阱(不召唤,场上留空)
	advance_to(duel, domain::Phase::MAIN_1);

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤怪兽 → 战斗阶段直接攻击
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::BATTLE);

	const auto hand_before = hand_of(duel, domain::Player::FIRST).size();
	const auto life_before = life_of(duel, domain::Player::FIRST);

	// 攻击宣言的响应窗口:对方(先手)可以发动盖放的陷阱
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());
	CHECK(selector.chain_accepts == 0);

	// 陷阱结算:先手抽 1 并送墓;攻击照常结算
	CHECK(hand_of(duel, domain::Player::FIRST).size() == hand_before + 1);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::FIRST) == life_before - 1000);
}

TEST_CASE("flow::Duel C1 盖放与召唤之际的候选分离,神之宣告破坏召唤中的怪兽")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode jar{33508719};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, jar, plain_trap, trigger_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {judgment, plain_trap};
	config.decks[1] = make_deck(10, trigger_monster);
	auto setting = false;
	auto flip = false;
	SUBCASE("通常召唤被无效") {}
	SUBCASE("盖放只开放盖放后的快速效果窗口")
	{
		setting = true;
	}
	SUBCASE("反转召唤被无效,变形壶不发动")
	{
		flip = true;
		config.decks[0] = make_deck(10, jar);
		config.decks[1] = {judgment, plain_trap, judgment};
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	if (flip)
	{
		REQUIRE(duel.normal_summon(hand_of(duel, config.first).front(), main_phase_column(), true).has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}
	const auto defender = duel.turn().turn_player();
	const auto hand = hand_of(duel, defender);
	const auto code = [](const state::reference_slot_type card) noexcept -> std::optional<domain::CardCode>
	{
		return card.get().code();
	};
	const auto counter = std::ranges::find(hand, judgment, code);
	const auto trap = std::ranges::find(hand, plain_trap, code);
	REQUIRE(counter != hand.end());
	REQUIRE(trap != hand.end());
	REQUIRE(duel.set_spell_trap(*counter, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	REQUIRE(duel.set_spell_trap(*trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto player = duel.turn().turn_player();
	const auto monster = flip ? field_of(duel, player).front() : hand_of(duel, player).front();
	const auto deck = zone_count(duel, player, domain::Zone::DECK);
	selector.chain_windows.clear();
	selector.chain_lengths.clear();
	selector.chain_accepts = setting ? 0 : 1;
	REQUIRE((flip ? duel.flip_summon(monster) : duel.normal_summon(monster, main_phase_column(), setting)).has_value());
	CHECK(zone_count(duel, player, domain::Zone::DECK) == deck);
	CHECK(duel.snapshot().normal_summoned == !flip);
	REQUIRE(!selector.chain_windows.empty());
	REQUIRE(selector.chain_windows.back().size() == 1);
	CHECK(selector.chain_windows.back().front().source == *trap);
	CHECK(selector.chain_lengths.back() == 0);
	if (setting)
	{
		CHECK(selector.chain_windows.size() == 1);
		CHECK(state::is_face_down(monster));
		CHECK(state::is_face_down(*counter));
		CHECK(life_of(duel, defender) == config.life_points);
		return;
	}

	// 自由时点的陷阱不能插入召唤之际,被无效后也只开一次响应窗口
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().source == *counter);
	CHECK(selector.chain_windows.front().front().effect.index == 0);
	CHECK(std::ranges::count(selector.chain_lengths, 0) == 2);
	CHECK(life_of(duel, defender) == 4000);
	CHECK(state::zone_of(monster) == domain::Zone::GRAVEYARD);
	CHECK_FALSE(monster.get().properly_summoned());
	const auto reason = monster.get().move_provenance().reason;
	CHECK(reason.contains(domain::Reason::DESTROY));
	CHECK(reason.contains(domain::Reason::EFFECT));
	CHECK_FALSE(reason.contains(domain::Reason::RULE));
}

TEST_CASE("flow::Duel C1 双方神之宣告:回合玩家先响应,第二环只能无效第一张的发动")
{
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = {judgment, judgment, plain_monster};
	config.decks[1] = make_deck(3, judgment);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto own = hand.front().get().code() == judgment ? hand.front() : hand.back();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(own, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto other = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.set_spell_trap(other, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto current = hand_of(duel, config.first);
	const auto monster = current.front().get().code() == plain_monster ? current.front() : current.back();
	selector.chain_accepts = 2;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	REQUIRE(selector.chain_windows[0].size() == 1);
	CHECK(selector.chain_windows[0].front().source == own);
	CHECK(selector.chain_windows[0].front().effect.index == 0);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_windows[1].front().source == other);
	CHECK(selector.chain_windows[1].front().effect.index == 1);
	CHECK(own.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(other.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK(state::is_face_up_attack(monster));
	CHECK(monster.get().properly_summoned());
}

TEST_CASE("flow::Duel C1 只无效通常召唤时按规则送墓")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {summon_negate_trap, summon_negate_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 91;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手什么都不做,把回合交给后手
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手盖 1 张反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);

	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_negate_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手召唤:之际窗口里后手用陷阱无效它
	advance_to(duel, domain::Phase::MAIN_1);

	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	selector.chain_accepts = 1;
	REQUIRE(duel.normal_summon(monster, main_phase_column(), false).has_value());
	CHECK(selector.chain_accepts == 0);

	// 召唤被无效:怪兽直接送墓,不算登场;召唤权已消耗;陷阱送墓
	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(duel.can_normal_summon(monster, main_phase_column()).error().reason == domain::RejectReason::ALREADY_PERFORMED);

	CHECK(monster.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK_FALSE(monster.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK_FALSE(monster.get().properly_summoned());
}

TEST_CASE("flow::Duel D5 攻击宣言后变更表示形式,先确认攻击是否继续")
{
	constexpr domain::CardCode moon{14087893};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode defense{70500067};
	constexpr domain::CardCode attack{70500068};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{moon, dragon, stone, defense, attack, damage_step_monster});
	REQUIRE(cards.has_value());

	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	bool direct = false;
	bool book_defender = false;
	bool turn_back = false;
	bool same_link = false;
	SUBCASE("月之书盖放攻击怪兽") {}
	SUBCASE("直接攻击时月之书盖放攻击怪兽")
	{
		direct = true;
	}
	SUBCASE("月之书盖放攻击对象,不卷回且照常翻面战破")
	{
		book_defender = true;
	}
	SUBCASE("连锁2将攻击怪兽变为守备,连锁1恢复攻击表示也不能继续攻击")
	{
		turn_back = true;
	}
	SUBCASE("同一环内转为守备再转回攻击表示")
	{
		turn_back = true;
		same_link = true;
	}

	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, first);
	const auto other = hand_of(duel, second);
	const auto attacker = *duel.handles().handle_of(other.front());
	const auto defender = *duel.handles().handle_of(own.front());
	const auto spell = *duel.handles().handle_of(own[1]);
	constexpr domain::MonsterPlacement monster{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(attacker).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	if (!direct)
	{
		auto& target = snapshot.state.cards.at(defender);
		target.code = stone;
		target.placement = monster;
	}
	// 攻方场上的测试怪兽在伤害计算时抽一张,用于区分攻击中止和没有战斗伤害
	auto& watcher = snapshot.state.cards.at(*duel.handles().handle_of(other[1]));
	watcher.code = damage_step_monster;
	watcher.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_DEFENSE};
	constexpr domain::SpellTrapPlacement set{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	auto& response = snapshot.state.cards.at(spell);
	response.code = turn_back ? attack : moon;
	response.placement = set;
	if (turn_back && !same_link)
	{
		auto& chained = snapshot.state.cards.at(*duel.handles().handle_of(other[2]));
		chained.code = defense;
		chained.placement = set;
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto source = *duel.handles().resolve(attacker);
	const auto target = *duel.handles().resolve(defender);
	const auto before = hand_of(duel, second).size();
	selector.chain_accepts = turn_back && !same_link ? 2 : 1;
	if (!book_defender && !turn_back)
	{
		selector.select_last_on_call = 1;
	}
	if (direct)
	{
		REQUIRE(duel.declare_direct_attack(source).has_value());
	}
	else
	{
		REQUIRE(duel.declare_attack(source, target).has_value());
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(state::zone_of(*duel.handles().resolve(spell)) == domain::Zone::GRAVEYARD);
	CHECK(source.get().has_attacked());
	CHECK(life_of(duel, first) == config.life_points);
	CHECK(life_of(duel, second) == config.life_points);
	CHECK(hand_of(duel, second).size() == before + (book_defender ? 1 : 0));
	CHECK(selector.calls == (turn_back ? 0 : 1));
	CHECK(selector.replay_calls == 0);
	if (book_defender)
	{
		CHECK(state::is_face_up_attack(source));
		CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
		CHECK(domain::is_face_up_defense(target.get().move_provenance().placement));
		return;
	}
	if (turn_back)
	{
		CHECK(state::is_face_up_attack(source));
		CHECK(source.get().position_changed());
		CHECK_FALSE(duel.can_declare_attack(source, target).has_value());
	}
	else
	{
		CHECK(state::is_face_down(source));
	}
	if (!direct)
	{
		CHECK(state::is_face_up_attack(target));
	}
}

TEST_CASE("flow::Duel D6 攻击卷回:宣言后对象消失,攻方选择直击或放弃")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {own_destroy_trap, own_destroy_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 93;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤 1 只怪兽,结束回合
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(first_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::SECOND);

	// 后手:召唤 1 只怪兽 + 盖 1 张"破坏自己怪兽"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);

	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == own_destroy_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	const auto defender = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(defender != second_hand.end());

	REQUIRE(duel.normal_summon(*defender, main_phase_column(), false).has_value());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手:攻击后手的怪兽;宣言窗口里后手用自己的陷阱破坏那只怪兽 → 卷回
	advance_to(duel, domain::Phase::BATTLE);

	const auto life_before = life_of(duel, domain::Player::SECOND);
	SUBCASE("继续直击")
	{
		selector.replay_index = 1;
	}
	SUBCASE("放弃攻击")
	{
		selector.replay_index = 0;
	}
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_attack(first_monster, *defender).has_value());
	CHECK(selector.chain_accepts == 0);

	CHECK(state::zone_of(defender->get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - (selector.replay_index == 1 ? 1000 : 0));
	CHECK(selector.replay_calls == 1);
	CHECK(selector.replay_player == domain::Player::FIRST);
	CHECK(selector.replay_attacker == first_monster);
	REQUIRE(selector.replay_choices.size() == 2);
	CHECK(std::holds_alternative<execution::CancelAttack>(selector.replay_choices[0]));
	CHECK(std::holds_alternative<execution::DirectAttack>(selector.replay_choices[1]));
	CHECK(first_monster.get().has_attacked());
	const auto again = duel.can_declare_direct_attack(first_monster);
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error().reason == domain::RejectReason::ALREADY_PERFORMED);
	advance_to(duel, domain::Phase::MAIN_2);
	const auto change = duel.can_change_position(first_monster, domain::Position::FACE_UP_DEFENSE);
	REQUIRE_FALSE(change.has_value());
	CHECK(change.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel D6 卷回只重新选择攻击对象,保留宣言与连锁结果")
{
	constexpr domain::CardCode return_trap{70500069};
	constexpr domain::CardCode watcher{70500070};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, weak_defense_monster, direct_attacker, zero_monster, return_trap, watcher});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);

	auto snapshot = duel.snapshot();
	const auto defenders = hand_of(duel, first);
	const auto attackers = hand_of(duel, second);
	const auto attacker = *duel.handles().handle_of(attackers[0]);
	const auto removed = *duel.handles().handle_of(defenders[0]);
	const auto remaining = *duel.handles().handle_of(defenders[1]);
	const auto extra = *duel.handles().handle_of(defenders[2]);
	const auto trap = *duel.handles().handle_of(defenders[3]);
	constexpr domain::MonsterPlacement front{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	auto& source = snapshot.state.cards.at(attacker);
	source.placement = front;
	// 攻击宣言时抽一,伤害步骤开始时恢复 100 LP,零伤害时也能分别计数
	auto& observer = snapshot.state.cards.at(*duel.handles().handle_of(attackers[1]));
	observer.code = watcher;
	observer.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_DEFENSE};
	auto& response = snapshot.state.cards.at(trap);
	response.code = return_trap;
	response.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	// 守方陷阱固定选择第一格回手。其余怪兽同名,按实例核对候选与战破对象。
	snapshot.state.cards.at(removed).placement = front;

	std::optional<flow::Handle> declared{removed};
	std::optional<flow::Handle> destroyed{};
	bool empty = false;
	bool direct = false;
	bool invalid = false;
	SUBCASE("只剩一只,重选该怪兽")
	{
		selector.replay_index = 1;
		destroyed = remaining;
	}
	SUBCASE("只剩一只,放弃攻击")
	{
		selector.replay_index = 0;
	}
	SUBCASE("离场的是其他怪兽,可以再次选择原对象")
	{
		declared = remaining;
		selector.replay_index = 1;
		destroyed = remaining;
	}
	SUBCASE("两只同名怪兽中选择第二只")
	{
		auto& another = snapshot.state.cards.at(extra);
		another.code = weak_defense_monster;
		another.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK};
		selector.replay_index = 2;
		destroyed = extra;
	}
	SUBCASE("有怪兽且效果允许直击")
	{
		source.code = direct_attacker;
		SUBCASE("放弃")
		{
			selector.replay_index = 0;
		}
		SUBCASE("直击")
		{
			selector.replay_index = 1;
			direct = true;
		}
		SUBCASE("攻击怪兽")
		{
			selector.replay_index = 2;
			destroyed = remaining;
		}
		SUBCASE("原本宣言直击,卷回后改选怪兽")
		{
			declared.reset();
			selector.replay_index = 2;
			destroyed = remaining;
		}
	}
	SUBCASE("攻击力为零,空场时仍要询问")
	{
		source.code = zero_monster;
		empty = true;
		SUBCASE("直击进入伤害步骤")
		{
			selector.replay_index = 1;
			direct = true;
		}
		SUBCASE("放弃跳过伤害步骤")
		{
			selector.replay_index = 0;
		}
	}
	SUBCASE("候选下标越界")
	{
		selector.replay_index = 2;
		invalid = true;
	}

	if (!empty)
	{
		auto& target = snapshot.state.cards.at(remaining);
		target.code = weak_defense_monster;
		target.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(attacker);
	const auto before = hand_of(duel, second).size();
	selector.chain_accepts = 1;
	const auto result = declared.has_value() ? duel.declare_attack(monster, *duel.handles().resolve(*declared)) : duel.declare_direct_attack(monster);
	if (invalid)
	{
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	}
	else
	{
		REQUIRE(result.has_value());
	}
	CHECK(selector.calls == 1);
	CHECK(selector.replay_calls == 1);
	CHECK(selector.replay_player == second);
	CHECK(selector.replay_attacker == monster);
	CHECK(state::zone_of(*duel.handles().resolve(removed)) == domain::Zone::HAND);
	CHECK(state::zone_of(*duel.handles().resolve(trap)) == domain::Zone::GRAVEYARD);
	CHECK(monster.get().has_attacked());
	CHECK(hand_of(duel, second).size() == before + 1);
	CHECK(life_of(duel, second) == config.life_points + (direct || destroyed.has_value() ? 100 : 0));
	const auto damage = (direct && !empty ? 1000 : 0) + (destroyed.has_value() ? 500 : 0);
	CHECK(life_of(duel, first) == config.life_points - damage);

	const auto& choices = selector.replay_choices;
	REQUIRE_FALSE(choices.empty());
	CHECK(std::holds_alternative<execution::CancelAttack>(choices.front()));
	std::size_t index = 1;
	if (empty || source.code == direct_attacker)
	{
		REQUIRE(index < choices.size());
		CHECK(std::holds_alternative<execution::DirectAttack>(choices[index]));
		index += 1;
	}
	for (const auto handle: {remaining, extra})
	{
		const auto card = *duel.handles().resolve(handle);
		if (!domain::is_monster_zone(snapshot.state.cards.at(handle).placement))
		{
			CHECK(state::zone_of(card) == domain::Zone::HAND);
			continue;
		}
		REQUIRE(index < choices.size());
		REQUIRE(std::holds_alternative<execution::AttackMonster>(choices[index]));
		CHECK(std::get<execution::AttackMonster>(choices[index]).target == card);
		CHECK(state::zone_of(card) == (destroyed == handle ? domain::Zone::GRAVEYARD : domain::Zone::MONSTER));
		index += 1;
	}
	CHECK(index == choices.size());
	advance_to(duel, domain::Phase::MAIN_2);
	const auto change = duel.can_change_position(monster, domain::Position::FACE_UP_DEFENSE);
	REQUIRE_FALSE(change.has_value());
	CHECK(change.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel 攻击:效果允许直击,但不能直接攻击自己的怪兽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {direct_attacker, direct_attacker, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = make_deck(10, plain_monster);
	config.hand_size = 5;
	config.seed = 101;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤"可以直接攻击"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto direct = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == direct_attacker;
		}
	);
	REQUIRE(direct != first_hand.end());
	REQUIRE(duel.normal_summon(*direct, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:召唤 1 只怪兽(先手场上就会有对方怪兽)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_monster = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(second_monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	advance_to(duel, domain::Phase::BATTLE);

	// 对方场上有怪兽,但"可以直接攻击"的效果让它仍然能直击
	CHECK(duel.can_declare_direct_attack(*direct).has_value());

	// 自己的怪兽永远不能作为宣言对象(攻击对象变更由效果另行处理)
	CHECK(duel.can_declare_attack(*direct, *direct).error().reason == domain::RejectReason::INVALID_TARGET);

	const auto life_before = life_of(duel, domain::Player::SECOND);
	REQUIRE(duel.declare_direct_attack(*direct).has_value());
	CHECK(selector.replay_calls == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - 1000);
}

TEST_CASE("flow::Duel 攻击对象变更:直接攻击被改成攻击怪兽")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {direct_attacker, direct_attacker, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = {redirect_trap, weak_defense_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 113;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤"可以直接攻击"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto attacker = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == direct_attacker;
		}
	);
	REQUIRE(attacker != first_hand.end());
	REQUIRE(duel.normal_summon(*attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:召唤弱怪兽 + 盖"攻击对象变更"陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto weak = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == weak_defense_monster;
		}
	);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == redirect_trap;
		}
	);
	REQUIRE(weak != second_hand.end());
	REQUIRE(trap != second_hand.end());

	REQUIRE(duel.normal_summon(*weak, main_phase_column(), false).has_value());
	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.turn().turn_player() == domain::Player::FIRST);

	// 先手宣言直接攻击(有直击效果,对方场上有怪兽也可以);
	// 宣言窗口里后手用陷阱把攻击对象改成自己那只弱怪兽
	advance_to(duel, domain::Phase::BATTLE);
	const auto life_before = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(*attacker).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(selector.replay_calls == 0);

	// 攻击打到弱怪兽身上:它被战斗破坏,且没有直击伤害
	CHECK(state::zone_of(weak->get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	// 战斗伤害按怪兽之间的攻守差(1000 - 500),不是直击的 1000
	CHECK(life_of(duel, domain::Player::SECOND) == life_before - 500);
	CHECK(state::zone_of(attacker->get()) == domain::Zone::MONSTER);
}

TEST_CASE("flow::Duel 攻击无效:攻击宣言窗口里无效攻击")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = {negate_attack_trap, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster, plain_monster};
	config.hand_size = 5;
	config.seed = 127;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤攻击者
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖攻击无效陷阱,同时召唤一只怪兽(这样直接攻击不成立,必须指定对象)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == negate_attack_trap;
		}
	);
	REQUIRE(trap != second_hand.end());

	const auto defender = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(defender != second_hand.end());
	REQUIRE(duel.normal_summon(*defender, main_phase_column(), false).has_value());

	constexpr domain::Placement set_placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手攻击;宣言窗口里后手用陷阱无效这次攻击
	advance_to(duel, domain::Phase::BATTLE);
	const auto life_before = life_of(duel, domain::Player::SECOND);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_attack(attacker, *defender).has_value());
	CHECK(selector.chain_accepts == 0);

	// 攻击被无效:没有伤害,双方怪兽都还在;陷阱送墓
	CHECK(selector.replay_calls == 0);
	CHECK(life_of(duel, domain::Player::SECOND) == life_before);
	CHECK(state::zone_of(attacker.get()) == domain::Zone::MONSTER);
	CHECK(state::zone_of(defender->get()) == domain::Zone::MONSTER);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);

	// 攻击已经宣言过:本回合不能再攻击
	CHECK(duel.can_declare_attack(attacker, *defender).error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel B3 手牌突进在伤害步骤开始至伤害计算前发动,神之宣告可以连锁")
{
	constexpr domain::CardCode rush{70046172};
	constexpr domain::CardCode moon{14087893};
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{rush, judgment, plain_monster, moon});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = {plain_monster, rush, moon};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto trap = hand_of(duel, config.first).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(trap, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto monster = std::ranges::find_if(hand,
	                                          [](const auto card) noexcept -> bool
	                                          {
		                                          return card.get().code() == plain_monster;
	                                          });
	REQUIRE(monster != hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::BATTLE);
	selector.chain_windows.clear();
	// 攻击宣言时月之书和突进都可选,进入伤害步骤后只有突进符合条件
	selector.chain_passes = 1;
	auto damage = 1000;
	auto life = config.life_points;
	SUBCASE("全程放过,伤害计算时不再提供突进") {}
	SUBCASE("伤害计算前发动突进")
	{
		selector.chain_passes = 2;
		selector.chain_accepts = 1;
		damage = 1700;
	}
	SUBCASE("伤害步骤开始时发动突进并被神之宣告无效")
	{
		selector.chain_accepts = 2;
		life /= 2;
	}
	const auto passed = selector.chain_accepts == 0;
	REQUIRE(duel.declare_direct_attack(*monster).has_value());
	REQUIRE(selector.chain_windows.size() >= 2);
	CHECK(selector.chain_windows.front().size() == 2);
	REQUIRE(selector.chain_windows[1].size() == 1);
	CHECK(selector.chain_windows[1].front().effect.code == rush);
	if (passed)
	{
		REQUIRE(selector.chain_windows.size() == 3);
		REQUIRE(selector.chain_windows.back().size() == 1);
		CHECK(selector.chain_windows.back().front().effect.code == rush);
	}
	CHECK(selector.chain_accepts == 0);
	CHECK(life_of(duel, config.first) == life - damage);
	CHECK(state::zone_of(trap) == (life == config.life_points ? domain::Zone::SPELL_TRAP : domain::Zone::GRAVEYARD));
}

TEST_CASE("flow::Duel 伤害步骤限制:只允许声明 DAMAGE_STEP 的效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	// 后手卡组只放这两种陷阱:保证开局能盖下两张(不需要召唤怪兽,先手直接攻击即可)
	config.decks[1] = {damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain, damage_step_trap_plain,
	                   damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop, damage_step_trap_prop};
	config.hand_size = 5;
	config.seed = 17;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:召唤攻击者
	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖两张"伤害步骤开始时"的陷阱(一张声明 DAMAGE_STEP,一张不声明)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand = hand_of(duel, domain::Player::SECOND);
	const auto plain_trap_card = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_step_trap_plain;
		}
	);
	const auto prop_trap_card = std::ranges::find_if(
		second_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_step_trap_prop;
		}
	);
	REQUIRE(plain_trap_card != second_hand.end());
	REQUIRE(prop_trap_card != second_hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	constexpr domain::Placement set_c2{domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*plain_trap_card, set_c1).has_value());
	REQUIRE(duel.set_spell_trap(*prop_trap_card, set_c2).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手直接攻击(后手空场);伤害步骤开始时,:只有声明 DAMAGE_STEP 的那张能发动
	advance_to(duel, domain::Phase::BATTLE);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	CHECK(state::zone_of(prop_trap_card->get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(plain_trap_card->get()) == domain::Zone::SPELL_TRAP);
}

TEST_CASE("flow::DSL 快照恢复后按原状态继续发动并在回合结束时清理")
{
	constexpr domain::CardCode code{70300060};
	constexpr dsl::EffectRef setter{.code = code, .index = 0};
	constexpr dsl::EffectRef reader{.code = code, .index = 1};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(4, code);
	config.decks[1] = make_deck(4, code);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, config.first).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
	CHECK_FALSE(duel.can_activate(source, reader).has_value());
	REQUIRE(duel.activate(source, setter).has_value());
	const auto snapshot = duel.snapshot();
	REQUIRE(duel.activate(source, reader).has_value());
	const auto after = duel.hash();
	REQUIRE(duel.restore(snapshot).has_value());
	const auto restored = field_of(duel, config.first).front();
	REQUIRE(duel.activate(restored, reader).has_value());
	CHECK(duel.hash() == after);
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	const state::Query query{duel.state()};
	CHECK_FALSE(query.has_state(restored, dsl::StateKey::of("guard_active")));
	CHECK(query.state_card(restored, dsl::StateKey::of("marked_card"), restored));
}

TEST_CASE("flow::Duel 条件判不出来时不把效果当成可用")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {unevaluable_spell, unevaluable_spell};
	config.decks[1] = {unevaluable_spell, unevaluable_spell};
	config.hand_size = 1;
	config.seed = 29;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	constexpr dsl::EffectRef effect{.code = unevaluable_spell, .index = 0};

	// 判不出来 != 可用:拒绝,且不给理由留空(UNKNOWN 不是 INFEASIBLE,但结果一样不可发动)
	CHECK_FALSE(duel.can_activate(source, effect).has_value());

	// 目录里仍然是"有这条候选、但不可用"
	const auto activations = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(activations.size() == 1);
	CHECK_FALSE(activations.front().available);

	// 发动被拒:不得先落场再失败(代价也不能付)
	CHECK_FALSE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(source.get()) == domain::Zone::HAND);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 1);
	CHECK(life_of(duel, domain::Player::FIRST) == 8000);
}

TEST_CASE("flow::Duel 一回合一次的效果只能用一次")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, limited_monster);
	config.decks[1] = make_deck(40, plain_monster);
	config.seed = 23;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef effect{.code = limited_monster, .index = 0};
	REQUIRE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);

	// 快照往返:次数仍在(恢复会作废旧引用,按 handle 重新取)
	const auto handle = duel.handles().handle_of(source);
	REQUIRE(handle.has_value());

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());

	const auto restored = duel.handles().resolve(*handle);
	REQUIRE(restored.has_value());
	const auto card = *restored;

	// 同一回合第二次:次数已到上限
	CHECK_FALSE(duel.can_activate(card, effect).has_value());
	CHECK_FALSE(duel.activate(card, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);

	// 经过对手一个回合后,TURN_PER_CARD 归零
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	CHECK(duel.can_activate(card, effect).has_value());
	REQUIRE(duel.activate(card, effect).has_value());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 7);
}

TEST_CASE("flow::Duel 卡名一回合一次跨同名卡生效")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(40, limited_spell);
	config.decks[1] = make_deck(40, plain_spell);
	config.hand_size = 2;
	config.seed = 31;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);

	constexpr dsl::EffectRef effect{.code = limited_spell, .index = 0};
	const auto first = std::ranges::find_if(
		hand,
		[&](const state::reference_slot_type card) noexcept -> bool
		{
			return duel.can_activate(card, effect).has_value();
		}
	);
	REQUIRE(first != hand.end());
	REQUIRE(duel.activate(*first, effect).has_value());

	// 另一张同名卡:卡名维度已经用过,这次不能再发动
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 2);

	for (const auto card: hand_of(duel, domain::Player::FIRST))
	{
		CHECK_FALSE(duel.can_activate(card, effect).has_value());
		CHECK_FALSE(duel.activate(card, effect).has_value());
	}

	// 下一回合(回合切换清掉 TURN_PER_NAME)可以再用
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto next_hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(!next_hand.empty());
	CHECK(duel.can_activate(next_hand.front(), effect).has_value());
}

TEST_CASE("flow::Duel 快照往返保持全量指纹")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 41;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto source = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());

	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == before);

	// 指纹覆盖阶段:推进后必须变化
	REQUIRE(duel.advance_phase().has_value());
	CHECK(duel.hash() != before);
}

TEST_CASE("flow::Duel 战斗后的快照保留战斗步骤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	// 第一回合没有战斗阶段:过掉双方各一个回合
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 打完一次攻击:战斗步骤停在 END,快照必须把它带回来
	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == before);
	CHECK(duel.turn().phase() == domain::Phase::BATTLE);
}

TEST_CASE("flow::Duel 快照自相矛盾时拒绝恢复")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	auto snapshot = duel.snapshot();

	// 把两张手牌塞进同一个怪兽区槽位
	constexpr domain::Placement slot{domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK}};

	auto placed = 0;
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (!std::holds_alternative<domain::HandPlacement>(card.placement))
		{
			continue;
		}

		card.placement = slot;

		if (++placed == 2)
		{
			break;
		}
	}

	REQUIRE(placed == 2);
	CHECK_FALSE(duel.restore(snapshot).has_value());
}

TEST_CASE("flow::Duel 战斗:攻击表示时攻击力低的一方被破坏并受伤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {weak_defense_monster, weak_defense_monster};
	config.decks[1] = {plain_monster, plain_monster};
	config.hand_size = 1;
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手用攻击表示出场
	advance_to(duel, domain::Phase::MAIN_1);
	const auto defender = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(defender, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_attack(attacker, defender).has_value());

	// 500 攻打 1000 攻:攻击方破坏,攻击方受差值伤害
	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(defender.get()) == domain::Zone::MONSTER);
	CHECK(life_of(duel, domain::Player::FIRST) == 7500);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 战斗:攻击力 0 的直接攻击不产生战斗伤害")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, zero_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 59;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::BATTLE);
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	// 0 攻打脸:不产生战斗伤害
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 攻击者在宣言窗口离场时战斗不成立")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, destroy_attacker_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 61;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto attacker = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(attacker, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手盖一张"攻击宣言时破坏攻击方"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == destroy_attacker_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手直接攻击:纪念的窗口里攻击者被破坏,战斗不成立
	advance_to(duel, domain::Phase::BATTLE);
	selector.chain_accepts = 1;
	REQUIRE(duel.declare_direct_attack(attacker).has_value());

	CHECK(selector.replay_calls == 0);
	CHECK(state::zone_of(attacker.get()) == domain::Zone::GRAVEYARD);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000);
}

TEST_CASE("flow::Duel 对手在我方结束阶段获得优先权")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, end_phase_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 71;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:直接结束
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖一张"结束阶段可发动"的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == end_phase_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手回合的结束阶段:回合玩家先放弃优先权,对手于是能发动盖放的陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto second_hand_before = zone_count(duel, domain::Player::SECOND, domain::Zone::HAND);

	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);

	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == second_hand_before + 1);
}

TEST_CASE("flow::Duel B3 手牌速攻魔法在自己回合的阶段窗口发动")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, quick_spell);
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 3;
	config.seed = 73;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	selector.chain_accepts = 1;
	REQUIRE(duel.initialize().has_value());
	// 先手不通常抽卡,仍有抽卡阶段的快速效果窗口
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 1);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 3);
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::STANDBY);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 3);

	// 对方回合不能从手牌发动
	selector.chain_accepts = 0;
	advance_to(duel, domain::Phase::END);
	selector.chain_windows.clear();
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.chain_windows.empty());
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	constexpr dsl::EffectRef effect{.code = quick_spell, .index = 0};
	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 4);

	// 主要阶段:可以发动
	REQUIRE(duel.can_activate(hand.front(), effect).has_value());

	// 战斗阶段的优先权窗口:发动一张(速攻魔法结算后送墓,效果抽 1)
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::BATTLE);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 3);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 4);

	// 主阶段 2 的窗口先空过
	advance_to(duel, domain::Phase::MAIN_2);

	// 结束阶段的窗口也能发动,窗口关闭后不能主动起链
	selector.chain_accepts = 1;
	advance_to(duel, domain::Phase::END);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 4);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 4);
	CHECK_FALSE(duel.can_activate(hand_of(duel, config.first).front(), effect).has_value());
}

TEST_CASE("flow::Duel B3 盖放当回合区分通常魔法和速攻魔法")
{
	const Fixture fixture{};
	TestSelector selector{};
	auto code = plain_spell;
	SUBCASE("通常魔法在自己主要阶段发动") {}
	SUBCASE("速攻魔法等到对方抽卡阶段才能响应")
	{
		code = quick_spell;
	}
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, code);
	config.decks[1] = make_deck(3, plain_monster);
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = hand_of(duel, config.first).front();
	const dsl::EffectRef effect{.code = code, .index = 0};
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(spell, placement).has_value());
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(entries.size() == 1);
	CHECK(entries.front().available == (code == plain_spell));
	CHECK(duel.can_activate(spell, effect).has_value() == entries.front().available);
	if (code == plain_spell)
	{
		REQUIRE(duel.activate(spell, effect).has_value());
	}
	else
	{
		const auto before = duel.hash();
		CHECK_FALSE(duel.activate(spell, effect).has_value());
		CHECK(duel.hash() == before);
		selector.chain_accepts = 1;
		advance_to(duel, domain::Phase::END);
		CHECK(selector.chain_accepts == 1);
		REQUIRE(duel.advance_phase().has_value());
		CHECK(selector.chain_accepts == 0);
	}
	CHECK(state::zone_of(spell) == domain::Zone::GRAVEYARD);
	CHECK(hand_of(duel, config.first).size() == 1);
}

TEST_CASE("flow::Duel B2 旋风和双龙卷不能选正在发动的自身")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode cyclone{5318639};
	constexpr domain::CardCode twin{43898403};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{cyclone, twin});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	auto spell = cyclone;
	SUBCASE("旋风") {}
	SUBCASE("双龙卷")
	{
		spell = twin;
	}
	flow::DuelConfig config{};
	config.hand_size = spell == cyclone ? 2 : 3;
	config.decks[0] = make_deck(config.hand_size, spell);
	config.decks[1] = config.decks[0];
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, player);
	const auto source = hand.back();
	const auto target = hand.front();
	const dsl::EffectRef effect{.code = spell, .index = 0};
	CHECK_FALSE(duel.can_activate(source, effect).has_value());
	REQUIRE(duel.set_spell_trap(target, domain::SpellTrapPlacement{.column = domain::FieldColumn::C5, .position = domain::Position::FACE_DOWN_DEFENSE}).has_value());
	const auto before = duel.hash();
	REQUIRE(duel.can_activate(source, effect).has_value());
	CHECK(selector.calls == 0);
	CHECK(duel.hash() == before);
	const auto activated = duel.activate(source, effect);
	REQUIRE(activated.has_value());
	CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
	CHECK(target.get().move_provenance().reason.contains(domain::Reason::DESTROY));
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::RULE));
	CHECK(selector.calls == (spell == cyclone ? 1 : 2));
}

TEST_CASE("flow::Duel B2 拒绝非法响应后仍结算已成立的前环")
{
	constexpr auto response = quick_spell;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{response, weak_defense_monster, damage_spell});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = {damage_spell, response, weak_defense_monster, weak_defense_monster};
	config.decks[1] = make_deck(config.hand_size, weak_defense_monster);
	TestSelector selector{};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto hand = hand_of(duel, config.first);
	const auto spell = std::ranges::find_if(hand,
	                                        [](const auto card) noexcept -> bool
	                                        {
		                                        return card.get().code() == damage_spell;
	                                        });
	REQUIRE(spell != hand.end());
	selector.chain_accepts = 1;
	selector.invalid_chain_index = true;
	const auto result = duel.activate(*spell, {.code = damage_spell, .index = 0});
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	CHECK(life_of(duel, domain::Player::SECOND) == config.life_points - 1000);
	CHECK(state::zone_of(*spell) == domain::Zone::GRAVEYARD);
	hand.erase(spell);
	CHECK(hand_of(duel, config.first) == hand);
	CHECK(zone_count(duel, config.first, domain::Zone::SPELL_TRAP) == 0);
}

TEST_CASE("flow::Duel B2 诱发结算后确认次数并保留在快照中")
{
	constexpr domain::CardCode trigger{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{trigger, plain_monster});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = {trigger, trigger};
	config.decks[1] = make_deck(2, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	REQUIRE(hand.size() == 1);
	REQUIRE(duel.normal_summon(hand.front(), main_phase_column(), false).has_value());
	CHECK(life_of(duel, config.first) == config.life_points + 100);
	const auto& uses = hand.front().get().effect_uses();
	REQUIRE(uses.size() == 2);
	for (const auto& use: uses)
	{
		CHECK(use.count == 1);
		CHECK(use.pending == 0);
	}
	const auto hash = duel.hash();
	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());
	CHECK(duel.hash() == hash);
}

TEST_CASE("flow::Duel 强欲之壶发动时必须能抽两张")
{
	constexpr domain::CardCode draw_two{55144522};
	constexpr dsl::EffectRef effect{.code = draw_two, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{draw_two});
	REQUIRE(cards.has_value());

	// 先手第一回合没有通常抽卡,起手后的余量就是发动时的余量
	// - 目录、可行性判定和实际发动必须一致,不足时魔法仍在手牌
	for (const auto remaining: {0uz, 1uz, 2uz})
	{
		CAPTURE(remaining);
		TestSelector selector{};
		flow::DuelConfig config{};
		config.decks[0] = make_deck(config.hand_size + remaining, draw_two);
		config.decks[1] = make_deck(10, draw_two);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		const auto before = duel.hash();
		const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
		REQUIRE(entries.size() == config.hand_size);
		for (const auto& entry: entries)
		{
			CHECK(entry.available == (remaining == 2));
		}
		CHECK(duel.can_activate(source, effect).has_value() == (remaining == 2));
		CHECK(duel.hash() == before);
		const auto activated = duel.activate(source, effect);
		if (remaining < 2)
		{
			REQUIRE_FALSE(activated.has_value());
			CHECK(activated.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
			CHECK(duel.hash() == before);
			CHECK(state::zone_of(source) == domain::Zone::HAND);
		}
		else
		{
			REQUIRE(activated.has_value());
			CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
			CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
		}
		CHECK_FALSE(duel.outcome().has_value());
	}
}

TEST_CASE("flow::Duel 合法发动后连锁响应使抽卡不足")
{
	constexpr domain::CardCode draw_two{55144522};
	constexpr domain::CardCode force_draw{70500044};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{draw_two, force_draw, damage_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, force_draw);
	// 后手起手五张、通常抽一张,发动时还剩2/3/4张,连锁二再令其抽二
	SUBCASE("连锁一处理时已无牌")
	{
		config.decks[1] = make_deck(8, draw_two);
	}
	SUBCASE("连锁一处理时只剩一张")
	{
		config.decks[1] = make_deck(9, draw_two);
	}
	SUBCASE("连锁一恰好抽完")
	{
		config.decks[1] = make_deck(10, draw_two);
	}
	SUBCASE("连锁二抽卡不足，连锁一不再造成伤害")
	{
		// 两张陷阱发动时都还剩三张,连锁三先抽二,连锁二只能抽到一张
		config.decks[1] = make_deck(9, damage_spell);
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = config.decks[1].front();
	const auto responses = spell == damage_spell ? 2uz : 1uz;
	for (const auto column: std::array{domain::FieldColumn::C1, domain::FieldColumn::C2} | std::views::take(responses))
	{
		const domain::Placement placement{domain::SpellTrapPlacement{.column = column, .position = domain::Position::FACE_DOWN_DEFENSE}};
		REQUIRE(duel.set_spell_trap(hand_of(duel, domain::Player::FIRST).front(), placement).has_value());
	}
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::SECOND).front();
	const dsl::EffectRef effect{.code = spell, .index = 0};
	const state::Query query{duel.state()};
	const auto remaining = query.deck_peek(domain::Player::SECOND, 4);
	REQUIRE(remaining.cards.size() >= 2);
	REQUIRE(duel.can_activate(source, effect).has_value());
	selector.chain_accepts = responses;
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(selector.chain_accepts == 0);
	CHECK(duel.chain().empty());
	CHECK(life_of(duel, domain::Player::FIRST) == config.life_points);
	for (const auto card: remaining.cards)
	{
		CHECK(state::zone_of(card) == domain::Zone::HAND);
	}
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 0);
	if (config.decks[1].size() == 10)
	{
		CHECK_FALSE(duel.outcome().has_value());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == 0);
	}
	else
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->winner == domain::Player::FIRST);
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
		// 原版内核发出胜负消息时尚未执行连锁结束送墓,终局快照应保留场上的魔陷
		CHECK(state::zone_of(source) == domain::Zone::SPELL_TRAP);
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::SPELL_TRAP) == responses);
		const auto snapshot = duel.snapshot();
		const auto hash = duel.hash();
		REQUIRE(duel.restore(snapshot).has_value());
		CHECK(duel.hash() == hash);
		CHECK(duel.catalog().empty());
	}
}

TEST_CASE("flow::Duel 抽卡不足时保留本环按实抽数进行的选择,停止追加召唤")
{
	// 夹具模拟星云新宇侠按实抽数选卡,另加一次召唤请求以区分两次选择的时点
	// - 实抽非零时在效果体内选卡,只有抽足三张才轮到流程层询问是否追加召唤
	constexpr domain::CardCode monster{70500046};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, plain_monster});
	REQUIRE(cards.has_value());
	for (const auto remaining: {0uz, 1uz, 2uz, 3uz})
	{
		CAPTURE(remaining);
		TestSelector selector{};
		flow::DuelConfig config{};
		config.decks[0] = make_deck(5 + remaining, monster);
		config.decks[1] = make_deck(10, plain_monster);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.normal_summon(source, main_phase_column(), false).has_value());
		REQUIRE(duel.activate(source, {.code = monster, .index = 0}).has_value());
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
		if (remaining == 3)
		{
			CHECK_FALSE(duel.outcome().has_value());
			CHECK(selector.calls == 2);
			CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 2);
			CHECK(hand_of(duel, domain::Player::FIRST).size() == 6);
			continue;
		}
		CHECK(hand_of(duel, domain::Player::FIRST).size() == 4 + remaining);
		CHECK(selector.calls == (remaining == 0 ? 0 : 1));
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 1);
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->winner == domain::Player::SECOND);
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
	}
}

TEST_CASE("flow::Duel 效果伤害令生命值归零后不再执行之后的抽卡")
{
	// 问答16121的实卡为失去LP,此处用效果伤害只验证归零后不再抽卡的先后关系
	// - 用剩余1 LP的对照组确认抽卡确实可执行
	constexpr domain::CardCode spell{70500047};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell});
	REQUIRE(cards.has_value());
	for (const auto life: {1000, 1001})
	{
		TestSelector selector{};
		flow::DuelConfig config{};
		config.life_points = life;
		config.decks[0] = make_deck(10, spell);
		config.decks[1] = make_deck(10, spell);
		flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
		REQUIRE(duel.initialize().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
		const auto source = hand_of(duel, domain::Player::FIRST).front();
		REQUIRE(duel.activate(source, {.code = spell, .index = 0}).has_value());
		CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == (life == 1000 ? 5 : 0));
		CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == (life == 1000 ? 5 : 0));
		if (life == 1000)
		{
			REQUIRE(duel.outcome().has_value());
			CHECK(duel.outcome()->winner == domain::Player::SECOND);
			CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		}
		else
		{
			CHECK_FALSE(duel.outcome().has_value());
		}
	}
}

TEST_CASE("flow::Duel 抽卡张数求值失败时报告结算错误")
{
	// 主动发动时没有关联事件,event_amount无法求值。即便卡组为空也不能据此判负
	constexpr domain::CardCode spell{70500049};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(5, spell);
	config.decks[1] = make_deck(10, spell);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto source = hand_of(duel, domain::Player::FIRST).front();
	const auto result = duel.activate(source, {.code = spell, .index = 0});
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().reason == domain::RejectReason::RESOLUTION_FAILED);
	CHECK(result.error().detail.contains("70500049"));
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(duel.chain().empty());
}

TEST_CASE("flow::Duel D4 变形壶在伤害计算前翻面,计算后发动")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode legend{79814787};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode rush{70046172};
	constexpr domain::CardCode watcher{70500065};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, dragon, legend, stone, rush, watcher});
	REQUIRE(cards.has_value());

	class JarSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		const state::CardInstance* defender{};
		std::vector<bool> face_up{};
		std::vector<int> attacker_lp{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			if (decision.length == 0 && defender != nullptr)
			{
				// 突进依次可在攻击宣言、伤害步骤开始、伤害计算前发动
				CHECK(decision.candidates.front().effect.code == domain::CardCode{70046172});
				face_up.push_back(state::is_face_up_defense(*defender));
			}
			return TestSelector::choose_chain(decision);
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			for (const auto& choice: decision.candidates)
			{
				if (choice.window.source == dsl::TriggerSource{domain::EventCode::FLIP})
				{
					CHECK_FALSE(decision.optional);
					CHECK(choice.window.payload.sole_card() == defender);
					CHECK(&choice.source.card.get() == defender);
					CHECK(state::is_face_up_defense(*defender));
					attacker_lp.push_back(life_of(*duel, domain::Player::SECOND));
				}
			}
			return TestSelector::choose_triggers(decision);
		}
	};

	JarSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 2;
	config.decks[0] = make_deck(8, dragon);
	config.decks[1] = make_deck(8, dragon);
	auto attack = dragon;
	auto target = jar;
	bool another = false;
	bool observe = false;
	SUBCASE("战破确定后仍在场上发动,结算后才送墓") {}
	SUBCASE("未战破时先扣除攻击方的战斗伤害")
	{
		attack = legend;
	}
	SUBCASE("战斗伤害决胜时不发动")
	{
		attack = legend;
		config.life_points = 300;
	}
	SUBCASE("另一张表侧变形壶不发动")
	{
		another = true;
		SUBCASE("被攻击的是变形壶") {}
		SUBCASE("被攻击的是其他怪兽")
		{
			target = stone;
		}
	}
	SUBCASE("抽卡不足决胜时不继续送墓")
	{
		config.decks[0].resize(6);
	}
	SUBCASE("战斗伤害、伤害计算后和反转诱发在同一条链")
	{
		attack = legend;
		observe = true;
	}

	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::BATTLE);
	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, first);
	const auto other = hand_of(duel, second);
	const auto defender = *duel.handles().handle_of(own.front());
	const auto attacker = *duel.handles().handle_of(other.front());
	auto& defending = snapshot.state.cards.at(defender);
	defending.code = target;
	defending.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	auto& attacking = snapshot.state.cards.at(attacker);
	attacking.code = attack;
	attacking.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(*duel.handles().handle_of(other.back())).code = rush;
	if (another || observe)
	{
		auto& extra = snapshot.state.cards.at(*duel.handles().handle_of(own.back()));
		extra.code = another ? jar : watcher;
		extra.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(defender);
	selector.defender = &monster.get();
	REQUIRE(duel.declare_attack(*duel.handles().resolve(attacker), monster).has_value());
	CHECK(selector.face_up == std::vector<bool>{false, false, true});
	if (config.life_points == 300)
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::LIFE_POINTS);
		CHECK(duel.outcome()->winner == first);
		CHECK(selector.attacker_lp.empty());
		CHECK(hand_of(duel, second).size() == 2);
		return;
	}
	if (target != jar)
	{
		CHECK(selector.attacker_lp.empty());
		CHECK(hand_of(duel, second).size() == 2);
		CHECK(state::zone_of(monster) == domain::Zone::GRAVEYARD);
		return;
	}
	CHECK(selector.attacker_lp == std::vector<int>{attack == legend ? 7700 : 8000});
	CHECK(hand_of(duel, second).size() == 5);
	if (observe)
	{
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{0, 0, 0, 3, 3});
	}
	if (config.decks[0].size() == 6)
	{
		REQUIRE(duel.outcome().has_value());
		CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
		CHECK(duel.outcome()->winner == second);
		CHECK(hand_of(duel, first).size() == 4);
		CHECK(state::is_face_up_defense(monster));
		return;
	}
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(hand_of(duel, first).size() == 5);
	CHECK(state::zone_of(monster) == (attack == legend ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
}

TEST_CASE("flow::Duel D4 效果翻面和反转召唤都只发动本次反转的变形壶")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode flip_spell{70500066};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, flip_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(8, jar);
	config.decks[1] = make_deck(8, jar);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto target = *duel.handles().handle_of(hand[0]);
	const auto other = *duel.handles().handle_of(hand[1]);
	const auto spell = *duel.handles().handle_of(hand[2]);
	snapshot.state.cards.at(target).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	snapshot.state.cards.at(other).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	snapshot.state.cards.at(spell).code = flip_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto monster = *duel.handles().resolve(target);
	SUBCASE("魔法结算后另开一条连锁,不算反转召唤")
	{
		REQUIRE(duel.activate(*duel.handles().resolve(spell), {.code = flip_spell, .index = 0}).has_value());
		CHECK_FALSE(monster.get().flip_summoned());
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1, 1, 1});
	}
	SUBCASE("反转召唤成功后发动一次")
	{
		REQUIRE(duel.flip_summon(monster).has_value());
		CHECK(monster.get().flip_summoned());
		CHECK(selector.chain_lengths == std::vector<execution::ChainResponseDecision::size_type>{1, 1});
	}
	CHECK_FALSE(duel.outcome().has_value());
	CHECK(monster.get().flipped());
	CHECK(state::is_face_up_attack(monster));
	CHECK_FALSE(duel.handles().resolve(other)->get().flipped());
	CHECK(hand_of(duel, domain::Player::FIRST).size() == 5);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == 5);
}

TEST_CASE("flow::Duel 变形壶必发并同时检查双方抽卡不足")
{
	constexpr domain::CardCode jar{33508719};
	constexpr domain::CardCode watcher{70500041};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{jar, watcher});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	std::optional<domain::Player> winner{};
	SUBCASE("先手抽四张，后手抽五张")
	{
		config.decks[0] = make_deck(10, jar);
		config.decks[1] = make_deck(11, watcher);
		winner = domain::Player::SECOND;
	}
	SUBCASE("先手抽五张，后手无牌")
	{
		config.decks[0] = make_deck(11, jar);
		config.decks[1] = make_deck(6, watcher);
		winner = domain::Player::FIRST;
	}
	SUBCASE("先手无牌，后手抽四张，双方均不足")
	{
		config.decks[0] = make_deck(6, jar);
		config.decks[1] = make_deck(10, watcher);
	}
	SUBCASE("双方各抽五张，恰好抽完")
	{
		config.decks[0] = make_deck(11, jar);
		config.decks[1] = make_deck(11, watcher);
	}
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::SECOND).front(), main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE_FALSE(duel.outcome().has_value());
	// 反转前双方都已通常抽过一张,后手的监听怪兽只见过先手的那次抽卡,已回复100 LP
	REQUIRE(life_of(duel, domain::Player::SECOND) == 8100);
	const auto first = zone_count(duel, domain::Player::FIRST, domain::Zone::DECK);
	const auto second = zone_count(duel, domain::Player::SECOND, domain::Zone::DECK);
	REQUIRE(first == config.decks[0].size() - 6);
	REQUIRE(second == config.decks[1].size() - 6);
	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::DECK) == 0);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 0);
	CHECK(hand_of(duel, domain::Player::FIRST).size() == first);
	CHECK(hand_of(duel, domain::Player::SECOND).size() == second);
	if (first == 5 && second == 5)
	{
		CHECK_FALSE(duel.outcome().has_value());
		return;
	}
	// 决胜组即使实际抽到了卡,也不再开启抽卡诱发窗口
	CHECK(life_of(duel, domain::Player::SECOND) == 8100);
	REQUIRE(duel.outcome().has_value());
	CHECK(duel.outcome()->reason == domain::WinReason::DECK_OUT);
	CHECK(duel.outcome()->winner == winner);
}

TEST_CASE("flow::Duel SEGOC 逐组询问双方,只将选中的效果入链")
{
	constexpr domain::CardCode mandatory{70500041};
	constexpr domain::CardCode optional{70500060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, quick_spell, mandatory, optional});
	REQUIRE(cards.has_value());

	class TriggerSelector final : public TestSelector
	{
	public:
		std::vector<std::pair<domain::Player, bool>> groups;
		bool duplicate{};

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			groups.emplace_back(decision.player, decision.optional);
			CHECK(decision.candidates.size() == (decision.optional ? 2 : 1));
			for (const auto& choice: decision.candidates)
			{
				CHECK(choice.controller == decision.player);
				CHECK(choice.optional == decision.optional);
			}
			if (!decision.optional)
			{
				return {0};
			}

			// 第一位玩家放弃,第二位玩家只选按实抽数回复的效果
			if (decision.player == domain::Player::FIRST)
			{
				return {};
			}
			return duplicate ? std::vector<std::size_t>{1, 1} : std::vector<std::size_t>{1};
		}
	};

	TriggerSelector selector{};
	SUBCASE("放弃和部分选择") {}
	SUBCASE("最后一组重复选择,此前各组也不入链")
	{
		selector.duplicate = true;
	}

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		const auto hand = hand_of(duel, player);
		REQUIRE(hand.size() >= 3);
		auto& forced = snapshot.state.cards.at(*duel.handles().handle_of(hand[0]));
		forced.code = mandatory;
		forced.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
		auto& choice = snapshot.state.cards.at(*duel.handles().handle_of(hand[1]));
		choice.code = optional;
		choice.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	}
	const auto source = duel.handles().handle_of(hand_of(duel, config.first)[2]);
	REQUIRE(source.has_value());
	snapshot.state.cards.at(*source).code = quick_spell;
	REQUIRE(duel.restore(snapshot).has_value());
	const auto spell = duel.handles().resolve(*source);
	REQUIRE(spell.has_value());
	const auto activated = duel.activate(*spell, {.code = quick_spell, .index = 0});

	const auto opponent = domain::opponent_of(config.first);
	CHECK(selector.groups == decltype(selector.groups){{config.first, false}, {opponent, false}, {config.first, true}, {opponent, true}});
	if (selector.duplicate)
	{
		REQUIRE_FALSE(activated.has_value());
		CHECK(activated.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
		CHECK(life_of(duel, config.first) == config.life_points);
		CHECK(life_of(duel, opponent) == config.life_points);
		return;
	}
	REQUIRE(activated.has_value());
	// 两张必发各为控制者回复100、为抽卡玩家回复11,选发只为第二位玩家回复1
	CHECK(life_of(duel, config.first) == config.life_points + 122);
	CHECK(life_of(duel, opponent) == config.life_points + 101);
}

TEST_CASE("flow::Duel C4 抽卡批次、选发时点与链后响应")
{
	constexpr domain::CardCode pot{55144522};
	constexpr domain::CardCode mandatory{70500041};
	constexpr domain::CardCode optional{70500060};
	constexpr domain::CardCode response{70500051};
	constexpr domain::CardCode negate{70500061};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, quick_spell, damage_spell, pot, mandatory, optional, response, negate});
	REQUIRE(cards.has_value());

	class DrawSelector final : public TestSelector
	{
	public:
		bool negate_effect{};
		bool offered{};
		execution::EventWindowList forced{};
		execution::EventWindowList when{};
		execution::EventWindowList whenever{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			for (const auto& [index, choice]: decision.candidates | std::views::enumerate)
			{
				// 只响应最初的发动。链后记录是否能响应抽一张,不发动盖卡
				if (choice.effect.code == domain::CardCode{70500051} && choice.effect.index == 3)
				{
					offered = true;
				}
				if (choice.effect.code == quick_spell || (choice.effect.code == domain::CardCode{70500061} && choice.effect.index == (negate_effect ? 1 : 0)))
				{
					return static_cast<std::size_t>(index);
				}
			}
			return std::nullopt;
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerOrderDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			for (const auto& choice: decision.candidates)
			{
				auto& events = !decision.optional ? forced : choice.source.index == 0 ? when : whenever;
				events.push_back(choice.window);
			}
			// 倒序入链。限一次的选发「场合」应使用玩家先选的那一批
			auto order = TestSelector::choose_triggers(decision);
			std::ranges::reverse(order);
			return order;
		}
	};

	DrawSelector selector{};
	auto first = quick_spell;
	std::optional<domain::CardCode> second{};
	SUBCASE("单独抽一张") {}
	SUBCASE("一次抽二是一批")
	{
		first = pot;
	}
	SUBCASE("抽一后处理伤害,错过抽卡时点")
	{
		first = damage_spell;
		second = quick_spell;
	}
	SUBCASE("同链先抽一再抽二,只有抽二仍可选发时")
	{
		first = pot;
		second = quick_spell;
	}
	SUBCASE("无效第一环的发动再抽一,保留抽卡时点")
	{
		first = damage_spell;
		second = negate;
	}
	SUBCASE("仅无效第一环效果再抽一,第一环仍经过处理")
	{
		first = pot;
		second = negate;
		selector.negate_effect = true;
	}

	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	// 直接预置局面,避免通常抽卡提前消耗观察怪兽的次数
	auto snapshot = duel.snapshot();
	const auto own = hand_of(duel, config.first);
	const auto other = hand_of(duel, domain::Player::SECOND);
	const auto source = duel.handles().handle_of(own.front());
	REQUIRE(source.has_value());
	snapshot.state.cards.at(*source).code = first;
	const auto place = [&](const auto card, const domain::CardCode code, const domain::Placement& placement) -> void
	{
		auto& entry = snapshot.state.cards.at(*duel.handles().handle_of(card));
		entry.code = code;
		entry.placement = placement;
	};
	place(other[0], mandatory, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	place(other[1], optional, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	place(other[2], response, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE});
	if (second)
	{
		place(*second == negate ? other[3] : own[1], *second, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE});
	}
	REQUIRE(duel.restore(snapshot).has_value());
	const auto top = state::Query{duel.state()}.deck_peek(config.first, 3);
	const auto spell = duel.handles().resolve(*source);
	REQUIRE(spell.has_value());
	REQUIRE(duel.activate(*spell, {.code = first, .index = 0}).has_value());

	const auto double_draw = first == pot && second != negate;
	const auto two_batches = double_draw && second == quick_spell;
	const auto damage = first == damage_spell && second == quick_spell;
	const auto missed = damage || selector.negate_effect;
	CHECK(selector.offered == (!missed && !double_draw));
	REQUIRE(selector.forced.size() == (two_batches ? 2 : 1));
	REQUIRE(selector.whenever.size() == selector.forced.size());
	REQUIRE(selector.when.size() == (missed ? 0 : 1));
	if (!missed)
	{
		CHECK(selector.when.front().payload.amount == (double_draw ? 2 : 1));
	}
	std::size_t offset{};
	for (const auto& [index, window]: selector.forced | std::views::enumerate)
	{
		const auto count = double_draw && (!two_batches || index == 1) ? 2uz : 1uz;
		CHECK(window.chain_link == (second && index == 0 ? 2 : 1));
		CHECK(window.current == (!missed && (!two_batches || index == 1)));
		CHECK(window.payload.player == config.first);
		CHECK(window.payload.amount == count);
		CHECK(std::ranges::equal(window.payload.cards, std::span{top.cards}.subspan(offset, count)));
		CHECK(selector.whenever[index].payload.cards == window.payload.cards);
		offset += count;
	}
	CHECK(life_of(duel, config.first) == 8000 + 11 * offset);
	CHECK(life_of(duel, domain::Player::SECOND) == 8000 - (damage ? 1000 : 0) + (two_batches ? 200 : 100) + (missed ? 0 : 1000) + (double_draw ? 2 : 1));
}

TEST_CASE("flow::Duel 通常抽卡和效果抽卡按次触发并保留抽卡玩家与张数")
{
	constexpr domain::CardCode watcher{70500041};
	constexpr domain::CardCode draw_two{55144522};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{watcher, draw_two, plain_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, watcher);

	SUBCASE("一次抽两张")
	{
		config.decks[1] = make_deck(10, draw_two);
	}
	SUBCASE("分两次各抽一张")
	{
		config.decks[1] = make_deck(10, plain_spell);
	}

	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	REQUIRE(duel.normal_summon(hand_of(duel, domain::Player::FIRST).front(), main_phase_column(), false).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8100);
	CHECK(life_of(duel, domain::Player::SECOND) == 8011);

	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const dsl::EffectRef effect{.code = config.decks[1].front(), .index = 0};
	REQUIRE(duel.activate(hand.front(), effect).has_value());
	CHECK(life_of(duel, domain::Player::FIRST) == 8200);
	if (effect.code == plain_spell)
	{
		CHECK(life_of(duel, domain::Player::SECOND) == 8022);
		REQUIRE(duel.activate(hand.back(), effect).has_value());
		CHECK(life_of(duel, domain::Player::FIRST) == 8300);
	}
	CHECK(life_of(duel, domain::Player::SECOND) == 8033);
}

TEST_CASE("flow::Duel 受到效果伤害时触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, damage_spell);
	config.decks[1] = make_deck(20, damage_watcher);
	config.seed = 79;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 后手先把"受到效果伤害时"的怪兽摆上场
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto watcher = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(watcher, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手发动效果伤害
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == damage_spell;
		}
	);
	REQUIRE(spell != hand.end());

	constexpr dsl::EffectRef effect{.code = damage_spell, .index = 0};
	REQUIRE(duel.activate(*spell, effect).has_value());

	// 1000 效果伤害 → 触发抽 1
	CHECK(life_of(duel, domain::Player::SECOND) == 7000);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == 6);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::DECK) == 13);
}

TEST_CASE("flow::Duel 有卡被除外时触发")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 起手 5 张里必定同时有怪兽和这张魔法(3 + 3 张里取 5)
	config.decks[0] = {plain_monster, plain_monster, plain_monster, banish_spell, banish_spell, banish_spell};
	config.decks[1] = make_deck(20, banish_watcher);
	config.hand_size = 5;
	config.seed = 83;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(monster != first_hand.end());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手摆上"有卡被除外时"的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto watcher = hand_of(duel, domain::Player::SECOND).front();
	REQUIRE(duel.normal_summon(watcher, domain::FieldColumn::C1, false).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手除外自己场上的怪兽
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == banish_spell;
		}
	);
	REQUIRE(spell != hand.end());

	const auto hand_before = zone_count(duel, domain::Player::SECOND, domain::Zone::HAND);
	constexpr dsl::EffectRef effect{.code = banish_spell, .index = 0};
	REQUIRE(duel.activate(*spell, effect).has_value());

	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::BANISHED) == 1);
	CHECK(zone_count(duel, domain::Player::SECOND, domain::Zone::HAND) == hand_before + 1);
}

TEST_CASE("flow::Duel C1 反转召唤之际:对方可以无效反转召唤")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_monster);
	// 后手卡组塞满反击陷阱:任何 5 张起手必定有牌可盖
	config.decks[1] = make_deck(16, flip_summon_negate_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 89;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 先手:盖放一只怪兽(里侧守备)
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	REQUIRE(state::is_face_down(monster.get()));

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖放"反转召唤之际无效"的反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == flip_summon_negate_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手反转召唤:之际窗口被无效 -> 怪兽送墓,不开"反转召唤成功"
	advance_to(duel, domain::Phase::MAIN_1);
	selector.chain_accepts = 1;
	REQUIRE(duel.flip_summon(monster).has_value());

	CHECK(state::zone_of(monster.get()) == domain::Zone::GRAVEYARD);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel 里侧表示的怪兽不能发动效果")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, ignition_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 101;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 第一回合:盖放
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(monster, main_phase_column(), true).has_value());
	REQUIRE(state::is_face_down(monster.get()));

	constexpr dsl::EffectRef effect{.code = ignition_monster, .index = 0};

	// 里侧:不能发动
	CHECK_FALSE(duel.can_activate(monster, effect).has_value());

	// 过掉双方回合,反转召唤后可以发动
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	REQUIRE(duel.flip_summon(monster).has_value());
	CHECK(state::is_face_up(monster.get()));
	CHECK(duel.can_activate(monster, effect).has_value());
}

TEST_CASE("flow::Duel B3 场地魔法盖放当回合即可发动并留场")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, plain_field_spell);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 103;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	// 第一回合:盖放场地魔法
	advance_to(duel, domain::Phase::MAIN_1);
	const auto spell = hand_of(duel, domain::Player::FIRST).front();
	constexpr domain::Placement field_slot{domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(spell, field_slot).has_value());
	CHECK(state::is_face_down(spell.get()));

	SUBCASE("盖放当回合发动") {}
	SUBCASE("下个自己回合发动")
	{
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::END);
		REQUIRE(duel.advance_phase().has_value());
		advance_to(duel, domain::Phase::MAIN_1);
	}

	constexpr dsl::EffectRef effect{.code = plain_field_spell, .index = 0};
	REQUIRE(duel.activate(spell, effect).has_value());

	CHECK(state::zone_of(spell.get()) == domain::Zone::FIELD_SPELL);
	CHECK(state::is_face_up(spell.get()));
}

TEST_CASE("flow::Duel B3 里侧陷阱不能以诱发效果入链")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 手牌恰好两张:一张怪兽 + 一张陷阱
	config.decks[0] = {plain_monster, summon_trigger_trap};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 2;
	config.seed = 107;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const auto hand = hand_of(duel, domain::Player::FIRST);
	REQUIRE(hand.size() == 2);

	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_trigger_trap;
		}
	);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == plain_monster;
		}
	);
	REQUIRE(trap != hand.end());
	REQUIRE(monster != hand.end());

	// 召唤成功时,里侧陷阱的诱发效果不能入链抽卡
	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());
	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	CHECK(state::zone_of(trap->get()) == domain::Zone::SPELL_TRAP);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == 0);
}

TEST_CASE("flow::Duel C2 追加召唤按产生请求的链环决定响应,成功诱发等到链后")
{
	// 模拟魍魉跋扈选手牌中无需解放的怪兽表侧召唤,另一环为抽一张或黑洞
	constexpr domain::CardCode grant{70500059};
	constexpr domain::CardCode hole{53129443};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode judgment{41420027};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{grant, judgment, trigger_monster, plain_trap, hole, dragon});
	REQUIRE(cards.has_value());

	class SummonSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		std::size_t declarations{};
		bool triggered{};
		std::size_t activations{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			if (duel == nullptr)
			{
				return std::nullopt;
			}
			const auto& chain = duel->chain();
			if (!chain.empty() && chain.front().effect_ref().code == trigger_monster)
			{
				// 召唤成功的必发抽卡另起一条链。原连锁两张陷阱已送墓
				triggered = true;
				CHECK(chain.size() == 1);
				CHECK(zone_count(*duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
			}
			if (decision.candidates.empty())
			{
				return std::nullopt;
			}
			if (decision.player == domain::Player::FIRST)
			{
				return 0;
			}

			// 放过两次魔陷卡的发动,只用神之宣告无效召唤
			CHECK(decision.candidates.size() == 1);
			if (decision.candidates.front().effect.index == 1)
			{
				++activations;
				CHECK(decision.length == activations);
				return std::nullopt;
			}
			++declarations;
			CHECK(decision.length == 0);
			CHECK(zone_count(*duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
			return invalid_chain_index ? decision.candidates.size() : 0;
		}
	};

	auto first = grant;
	auto second = plain_trap;
	SummonSelector selector{};
	SUBCASE("连锁 1 召唤,即使有第二环也能无效") {}
	SUBCASE("连锁 1 召唤之际响应越界,仍处理召唤成功的必发效果")
	{
		selector.invalid_chain_index = true;
	}
	SUBCASE("连锁 2 召唤,第一环抽卡后再处理召唤成功诱发")
	{
		std::swap(first, second);
	}
	SUBCASE("连锁 2 召唤的怪兽可被第一环黑洞破坏,离场后不发动场上诱发")
	{
		first = hole;
		second = grant;
	}
	flow::DuelConfig config{};
	config.hand_size = 3;
	config.decks[0] = make_deck(8, trigger_monster);
	config.decks[1] = make_deck(5, judgment);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	// 预置两张盖卡,保证各分支的手牌、卡组和盖放回合一致
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto set_card = [&](const std::size_t index, const domain::CardCode code, const domain::FieldColumn column) -> void
	{
		auto& record = snapshot.state.cards.at(*duel.handles().handle_of(hand[index]));
		record.code = code;
		record.placement = domain::SpellTrapPlacement{.column = column, .position = domain::Position::FACE_DOWN_DEFENSE};
	};
	set_card(0, first, domain::FieldColumn::C1);
	set_card(1, second, domain::FieldColumn::C2);
	if (first == hole)
	{
		// 黑洞发动时对方场上已有怪兽,结算时连同新召唤的怪兽一起破坏
		const auto opponent = hand_of(duel, domain::Player::SECOND).front();
		auto& record = snapshot.state.cards.at(*duel.handles().handle_of(opponent));
		record.code = dragon;
		record.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	}
	const auto source = duel.handles().handle_of(hand.front());
	REQUIRE(source.has_value());
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto counter = hand_of(duel, domain::Player::SECOND).front();
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(counter, placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto monster = hand_of(duel, config.first).front();
	const auto deck = zone_count(duel, config.first, domain::Zone::DECK);
	selector.duel = &duel;
	const auto spell_trap = duel.handles().resolve(*source);
	REQUIRE(spell_trap.has_value());
	const auto result = duel.activate(*spell_trap, {.code = first, .index = 0});
	REQUIRE(result.has_value() == !selector.invalid_chain_index);
	if (!result)
	{
		CHECK(result.error().reason == domain::RejectReason::INVALID_TARGET);
	}
	const auto negated = first == grant && !selector.invalid_chain_index;
	const auto remains = !negated && first != hole;
	CHECK_FALSE(duel.snapshot().normal_summoned);
	CHECK(selector.activations == 2);
	CHECK(selector.declarations == (first == grant ? 1 : 0));
	CHECK(life_of(duel, domain::Player::SECOND) == (negated ? 4000 : 8000));
	CHECK(state::is_face_down(counter) == !negated);
	CHECK(selector.triggered == remains);
	CHECK(state::zone_of(monster) == (remains ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
	CHECK(monster.get().properly_summoned() == !negated);
	if (first == hole)
	{
		CHECK(monster.get().move_provenance().reason.contains(domain::Reason::DESTROY));
		CHECK(field_of(duel, domain::Player::SECOND).empty());
	}
	const auto drawn = negated ? 1uz : remains ? 2uz : 0uz;
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == deck - drawn);
}

TEST_CASE("flow::Duel D1 墓地起动只列出明确声明的效果,由所选实例支付代价")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{priest, stone, spirit, fusion, dragon, ignition_monster, plain_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 6;
	config.decks[0] = make_deck(8, dragon);
	config.decks[1] = make_deck(8, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	auto code = priest;
	auto candidate = spirit;
	SUBCASE("祭司送墓对象后苏生另一张白色灵龙") {}
	SUBCASE("白石除外自身回收青眼白龙")
	{
		code = stone;
		candidate = dragon;
	}
	SUBCASE("白石可以选择未正规召唤的究极龙,送回额外卡组")
	{
		code = stone;
		candidate = fusion;
	}

	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const std::array setup{code, code, candidate, ignition_monster, plain_spell, spirit};
	std::array<flow::Handle, setup.size()> handles{};
	for (std::size_t index = 0; index < setup.size(); ++index)
	{
		handles[index] = *duel.handles().handle_of(hand[index]);
		auto& record = snapshot.state.cards.at(handles[index]);
		record.code = setup[index];
		record.placement = domain::GraveyardPlacement{.index = static_cast<domain::GraveyardPlacement::size_type>(index)};
	}
	snapshot.state.cards.at(handles.back()).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto other = duel.handles().resolve(handles[0]).value();
	const auto source = duel.handles().resolve(handles[1]).value();
	const auto blue_eyes = duel.handles().resolve(handles[2]).value();
	const auto target = duel.handles().resolve(handles.back()).value();
	CHECK_FALSE(duel.can_activate(*duel.handles().resolve(handles[3]), {.code = ignition_monster, .index = 0}).has_value());
	CHECK_FALSE(duel.can_activate(*duel.handles().resolve(handles[4]), {.code = plain_spell, .index = 0}).has_value());
	const dsl::EffectRef effect{.code = code, .index = 1};
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	CHECK(entries.size() == 2);
	for (const auto handle: {handles[0], handles[1]})
	{
		const flow::ActivateAction expected{.card = handle, .effect = effect};
		CHECK(std::ranges::any_of(
			entries,
			[&](const flow::CatalogEntry& entry) noexcept -> bool
			{
			return entry.available && std::get<flow::ActivateAction>(entry.action) == expected;
			}
		));
	}
	REQUIRE(duel.can_activate(source, effect).has_value());
	CHECK(selector.calls == 0);
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(other) == domain::Zone::GRAVEYARD);
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::COST));
	if (code == priest)
	{
		CHECK(selector.calls == 2);
		CHECK(state::zone_of(source) == domain::Zone::DECK);
		CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
		CHECK(state::zone_of(blue_eyes) == domain::Zone::MONSTER);
	}
	else
	{
		CHECK(selector.calls == 1);
		CHECK(state::zone_of(source) == domain::Zone::BANISHED);
		CHECK(state::zone_of(blue_eyes) == (candidate == fusion ? domain::Zone::EXTRA_DECK : domain::Zone::HAND));
	}
	const auto second = duel.can_activate(other, effect);
	REQUIRE_FALSE(second.has_value());
	CHECK(second.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel D2 死者苏生只能选择满足苏生限制的墓地怪兽")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode dragon{89631139};
	constexpr dsl::EffectRef effect{.code = reborn, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, fusion, dragon});
	REQUIRE(cards.has_value());

	class RebornSelector final : public TestSelector
	{
	public:
		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK(decision.candidates.size() == 1);
			CHECK(decision.min == 1);
			CHECK(decision.max == 1);
			return TestSelector::select_cards(decision);
		}
	};

	RebornSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = domain::total_field_columns + 2;
	config.decks[0] = make_deck(config.hand_size + 1, dragon);
	config.decks[1] = make_deck(config.hand_size + 1, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto spell = *duel.handles().handle_of(hand.front());
	const auto improper = *duel.handles().handle_of(hand.back());
	const auto target = *duel.handles().handle_of(hand_of(duel, domain::Player::SECOND).back());
	auto snapshot = duel.snapshot();
	snapshot.state.cards.at(spell).code = reborn;
	snapshot.state.cards.at(improper).code = fusion;
	snapshot.state.cards.at(improper).placement = domain::GraveyardPlacement{};
	std::optional<domain::RejectReason> rejection{};
	SUBCASE("双方墓地均为空,发动不可用")
	{
		snapshot.state.cards.at(improper).placement = domain::ExtraDeckPlacement{};
		rejection = domain::RejectReason::INVALID_TARGET;
	}
	SUBCASE("仅有直接送墓的究极龙,发动不可用")
	{
		rejection = domain::RejectReason::INVALID_TARGET;
	}
	SUBCASE("墓地有合法对象,发动方的主怪兽区已满")
	{
		for (const auto [index, column]: domain::field_columns | std::views::enumerate)
		{
			auto& record = snapshot.state.cards.at(*duel.handles().handle_of(hand[index + 1]));
			record.placement = domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK};
		}
		rejection = domain::RejectReason::CANNOT_ACTIVATE;
	}
	SUBCASE("混有对方墓地的青眼白龙,只选它并召唤到自己场上") {}
	SUBCASE("对方另一张究极龙有正规召唤记录,可以苏生")
	{
		auto& record = snapshot.state.cards.at(target);
		record.code = fusion;
		record.permanent_flags.add_with(state::PermanentFlag::PROPERLY_SUMMONED);
	}
	const auto available = !rejection.has_value();
	if (rejection != domain::RejectReason::INVALID_TARGET)
	{
		snapshot.state.cards.at(target).placement = domain::GraveyardPlacement{};
	}

	REQUIRE(duel.restore(snapshot).has_value());
	const auto source = duel.handles().resolve(spell).value();
	const auto before = duel.hash();
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(entries.size() == 1);
	CHECK(entries.front().available == available);
	const auto check = duel.can_activate(source, effect);
	REQUIRE(check.has_value() == available);
	CHECK(selector.calls == 0);
	CHECK(duel.hash() == before);
	const auto activated = duel.activate(source, effect);
	REQUIRE(activated.has_value() == available);
	if (!available)
	{
		CHECK(entries.front().reason == rejection);
		CHECK(check.error().reason == entries.front().reason);
		CHECK(activated.error().reason == entries.front().reason);
		CHECK(selector.calls == 0);
		CHECK(duel.hash() == before);
		return;
	}
	CHECK(selector.calls == 1);
	CHECK(state::zone_of(*duel.handles().resolve(improper)) == domain::Zone::GRAVEYARD);
	const auto field = field_of(duel, config.first);
	REQUIRE(field.size() == 1);
	CHECK(duel.handles().handle_of(field.front()) == target);
}

TEST_CASE("flow::Duel C2 神之宣告只能响应死者苏生的发动,不能响应处理中的特殊召唤")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, reborn, dragon});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 1;
	config.decks[0] = make_deck(3, judgment);
	config.decks[1] = {reborn, dragon};
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr domain::Placement placement{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(hand_of(duel, config.first).front(), placement).has_value());
	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	constexpr auto player = domain::Player::SECOND;
	auto snapshot = duel.snapshot();
	for (auto& card: snapshot.state.cards | std::views::values)
	{
		if (card.code == dragon)
		{
			card.placement = domain::GraveyardPlacement{};
		}
	}
	REQUIRE(duel.restore(snapshot).has_value());
	REQUIRE(duel.activate(hand_of(duel, player).front(), {.code = reborn, .index = 0}).has_value());
	REQUIRE(selector.chain_windows.size() == 2);
	REQUIRE(selector.chain_windows.front().size() == 1);
	CHECK(selector.chain_windows.front().front().effect.code == judgment);
	CHECK(selector.chain_windows.front().front().effect.index == 1);
	CHECK(selector.chain_windows.back().empty());
	const auto field = field_of(duel, player);
	REQUIRE(field.size() == 1);
	CHECK(field.front().get().code() == dragon);
}

TEST_CASE("flow::Duel C2 效果授予的通召可以被无效")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	// 起手 5 张(共 6 张牌里取 5):一定有这张魔法,也有怪兽
	config.decks[0] = {grant_summon_spell, grant_summon_spell, plain_monster, plain_monster, plain_monster, plain_monster};
	config.decks[1] = make_deck(16, summon_negate_trap);
	config.decks[1].insert(config.decks[1].end(), 4, plain_monster);
	config.hand_size = 5;
	config.seed = 109;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 后手:盖放"无效通常召唤"的反击陷阱
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, domain::Player::SECOND);
	const auto trap = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == summon_negate_trap;
		}
	);
	REQUIRE(trap != hand.end());

	constexpr domain::Placement set_c1{domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}};
	REQUIRE(duel.set_spell_trap(*trap, set_c1).has_value());

	advance_to(duel, domain::Phase::END);
	REQUIRE(duel.advance_phase().has_value());

	// 先手:发动"授予一次通常召唤";召唤宣言之际被无效
	advance_to(duel, domain::Phase::MAIN_1);
	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto spell = std::ranges::find_if(
		first_hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == grant_summon_spell;
		}
	);
	REQUIRE(spell != first_hand.end());

	constexpr dsl::EffectRef effect{.code = grant_summon_spell, .index = 0};
	selector.chain_accepts = 1;
	REQUIRE(duel.activate(*spell, effect).has_value());

	// 怪兽被无效送墓:场上一只不剩,墓地是"魔法 + 被无效的怪兽"
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::MONSTER) == 0);
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::GRAVEYARD) == 2);
	CHECK(state::zone_of(trap->get()) == domain::Zone::GRAVEYARD);
}

TEST_CASE("flow::Duel 快照保留持续修饰")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = make_deck(20, lingering_attack_monster);
	config.decks[1] = make_deck(20, plain_monster);
	config.seed = 43;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto card = hand_of(duel, domain::Player::FIRST).front();
	REQUIRE(duel.normal_summon(card, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef effect{.code = lingering_attack_monster, .index = 0};
	REQUIRE(duel.activate(card, effect).has_value());
	REQUIRE(query.lingering_modifiers().size() == 1);

	const auto before = duel.hash();

	const auto snapshot = duel.snapshot();
	REQUIRE(duel.restore(snapshot).has_value());

	// 持续修饰必须随快照回来(指纹覆盖它)
	CHECK(duel.hash() == before);
	CHECK(query.lingering_modifiers().size() == 1);
}

TEST_CASE("flow::Duel 效果被无效后仍可发动,但结算什么都不做")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {negate_effects_spell, negate_effects_spell, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 5;
	config.seed = 47;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == disabled_effect_monster;
		}
	);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == negate_effects_spell;
		}
	);
	REQUIRE(monster != hand.end());
	REQUIRE(spell != hand.end());

	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef monster_effect{.code = disabled_effect_monster, .index = 0};
	constexpr dsl::EffectRef spell_effect{.code = negate_effects_spell, .index = 0};

	// 无效化
	REQUIRE(duel.activate(*spell, spell_effect).has_value());
	CHECK(query.effects_negated(monster->get()));

	// 发动本身仍然允许(无效的是效果,不是发动)
	CHECK(duel.can_activate(*monster, monster_effect).has_value());

	// 但结算什么都不做:手牌不变
	const auto hand_before = zone_count(duel, domain::Player::FIRST, domain::Zone::HAND);
	REQUIRE(duel.activate(*monster, monster_effect).has_value());
	CHECK(zone_count(duel, domain::Player::FIRST, domain::Zone::HAND) == hand_before);
}

TEST_CASE("flow::Duel 不能发动效果时被拒")
{
	const Fixture fixture{};
	TestSelector selector{};

	flow::DuelConfig config{};
	config.decks[0] = {cannot_activate_spell, cannot_activate_spell, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster, disabled_effect_monster};
	config.decks[1] = make_deck(20, plain_monster);
	config.hand_size = 5;
	config.seed = 53;

	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	const state::Query query{duel.state()};

	const auto hand = hand_of(duel, domain::Player::FIRST);
	const auto monster = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == disabled_effect_monster;
		}
	);
	const auto spell = std::ranges::find_if(
		hand,
		[](const state::reference_slot_type card) noexcept -> bool
		{
			return card.get().code() == cannot_activate_spell;
		}
	);
	REQUIRE(monster != hand.end());
	REQUIRE(spell != hand.end());

	REQUIRE(duel.normal_summon(*monster, main_phase_column(), false).has_value());

	constexpr dsl::EffectRef monster_effect{.code = disabled_effect_monster, .index = 0};
	constexpr dsl::EffectRef spell_effect{.code = cannot_activate_spell, .index = 0};

	REQUIRE(duel.can_activate(*monster, monster_effect).has_value());
	REQUIRE(duel.activate(*spell, spell_effect).has_value());

	CHECK(query.cannot_activate_effects(monster->get()));

	const auto rejected = duel.can_activate(*monster, monster_effect);
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::CANNOT_ACTIVATE);
}

TEST_CASE("flow::DuelSession D6 连锁、付费选对象、卷回可分别等待并只恢复一次")
{
	using Status = flow::DuelSession::Status;
	using Request = flow::DecisionRequest;
	constexpr auto defender = domain::Player::FIRST;
	constexpr auto attacker = domain::Player::SECOND;
	constexpr domain::CardCode watcher{70500070}, trap{70500071};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, weak_defense_monster, direct_attacker, watcher, trap});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.seed = 42;
	for (auto& deck: config.decks)
	{
		deck.assign(12, plain_monster);
	}

	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::BATTLE);
	auto setup = baseline.snapshot();
	const auto put = [&](const state::reference_slot_type card, const domain::CardCode code, const domain::Placement placement)
	{
		const auto handle = *baseline.handles().handle_of(card);
		auto& record = setup.state.cards.at(handle);
		record.code = code;
		record.placement = placement;
		return handle;
	};
	const auto own = hand_of(baseline, attacker);
	const auto other = hand_of(baseline, defender);
	constexpr domain::MonsterPlacement first{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
	constexpr domain::MonsterPlacement second{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK};
	const auto source = put(own.at(0), direct_attacker, first);
	const auto observer = put(own.at(1), watcher, second);
	const auto removed = put(other.at(0), plain_monster, first);
	const auto remaining = put(other.at(1), weak_defense_monster, second);
	const auto response = put(other.at(2), trap, domain::SpellTrapPlacement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE});
	const flow::DeclareAttackAction attack{source, removed};
	flow::DuelSession session{1, *cards, config};
	flow::PlayerViewBuilder defender_view{defender};
	flow::PlayerViewBuilder attacker_view{attacker};
	CHECK_FALSE(session.start(attack).has_value());
	REQUIRE(session.restore(setup).has_value());
	const auto initial = session.hash();
	CHECK_FALSE(session.start({source, flow::Handle{}}).has_value());
	CHECK_FALSE(session.start({source, observer}).has_value());
	CHECK(session.hash() == initial);

	SUBCASE("宣言直击后放过连锁,动作结束后继续下一次攻击")
	{
		REQUIRE(session.start({source, std::nullopt}).value() == Status::WAITING);
		const auto request = session.pending().value();
		REQUIRE(session.reply(defender, request.id, {}).value() == Status::IDLE);
		CHECK_FALSE(session.pending().has_value());
		REQUIRE(session.start({observer, removed}).value() == Status::WAITING);
		CHECK(session.pending()->id.sequence > request.id.sequence);
		CHECK_FALSE(session.reply(defender, request.id, {0}).has_value());
	}

	SUBCASE("攻击直接决胜")
	{
		setup.state.player_boards[0].life_points = 500;
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(session.start({source, std::nullopt}).value() == Status::WAITING);
		REQUIRE(session.reply(defender, session.pending()->id, {}).value() == Status::FINISHED);
		CHECK(session.snapshot()->outcome.has_value());
		for (auto* builder: {&defender_view, &attacker_view})
		{
			CHECK_FALSE(session.pending_view(*builder).value().has_value());
			const auto view = session.player_view(*builder).value();
			REQUIRE(view.outcome.has_value());
			CHECK(view.outcome->winner == attacker);
		}
		CHECK_FALSE(session.start(attack).has_value());
	}

	SUBCASE("两局分别等待,关闭其中一局不影响另一局")
	{
		REQUIRE(session.start(attack).value() == Status::WAITING);
		const auto chain = session.pending().value();
		{
			flow::DuelSession other_session{2, *cards, config};
			REQUIRE(other_session.restore(setup).has_value());
			REQUIRE(other_session.start(attack).value() == Status::WAITING);
			CHECK_FALSE(other_session.reply(defender, chain.id, {0}).has_value());
			REQUIRE(other_session.reply(defender, other_session.pending()->id, {0}).value() == Status::WAITING);
			CHECK(std::holds_alternative<Request::CardSelectionDecision>(other_session.pending()->payload));
		}
		CHECK(session.pending()->id == chain.id);
		REQUIRE(session.reply(defender, chain.id, {}).value() == Status::IDLE);
	}

	SUBCASE("两项必发需要完整且无重复的顺序")
	{
		const auto another = put(own.at(2), watcher, domain::MonsterPlacement{domain::FieldColumn::C3, domain::Position::FACE_UP_ATTACK});
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(session.start(attack).value() == Status::WAITING);
		const auto request = session.pending().value();
		CHECK(request.player == attacker);
		const auto& triggers = std::get<Request::TriggerOrderDecision>(request.payload);
		CHECK_FALSE(triggers.optional);
		REQUIRE(triggers.candidates.size() == 2);
		CHECK(triggers.candidates[0].source == observer);
		CHECK(triggers.candidates[1].source == another);
		const auto before = session.hash();
		CHECK_FALSE(session.reply(attacker, request.id, {0}).has_value());
		CHECK_FALSE(session.reply(attacker, request.id, {1, 1}).has_value());
		CHECK_FALSE(session.reply(attacker, request.id, {0, 2}).has_value());
		CHECK(session.pending()->id == request.id);
		CHECK(session.hash() == before);

		REQUIRE(session.reply(attacker, request.id, {1, 0}).value() == Status::WAITING);
		const auto chain = session.pending().value();
		CHECK(std::get<Request::ChainResponseDecision>(chain.payload).length == 2);
		REQUIRE(session.reply(defender, chain.id, {}).value() == Status::WAITING);
		const auto damage = session.pending().value();
		CHECK(std::get<Request::TriggerOrderDecision>(damage.payload).candidates.size() == 2);
		REQUIRE(session.reply(attacker, damage.id, {0, 1}).value() == Status::IDLE);
		CHECK(session.snapshot()->state.player_boards[1].life_points == 8200);
	}

	SUBCASE("等待点与同步结果对照")
	{
		const auto verify_pending = [&](const domain::Player player, const std::uint64_t sequence, const std::size_t invalid)
		{
			const auto before = session.hash();
			const auto request = session.pending().value();
			CHECK(request.player == player);
			CHECK(request.id.sequence == sequence);
			const auto defending = session.player_view(defender_view).value();
			const auto attacking = session.player_view(attacker_view).value();
			CHECK(defending.life_points[0] == (sequence == 1 ? 8000 : 7500));
			CHECK(attacking.life_points == defending.life_points);
			CHECK_FALSE(session.catalog().has_value());
			CHECK_FALSE(session.expand(flow::CatalogAction::DECLARE_ATTACK).has_value());
			CHECK_FALSE(session.snapshot().has_value());
			CHECK_FALSE(session.restore(setup).has_value());
			CHECK_FALSE(session.start(attack).has_value());
			CHECK_FALSE(session.reply(domain::opponent_of(player), request.id, {0}).has_value());
			CHECK_FALSE(session.reply(player, {2, sequence}, {0}).has_value());
			CHECK_FALSE(session.reply(player, {1, sequence - 1}, {0}).has_value());
			CHECK_FALSE(session.reply(player, request.id, {invalid}).has_value());
			CHECK_FALSE(session.reply(player, request.id, {0, 0}).has_value());
			CHECK(session.pending()->id == request.id);
			CHECK(session.hash() == before);
			return request;
		};

		REQUIRE(session.start(attack).value() == Status::WAITING);
		const auto chain = verify_pending(defender, 1, 1);
		const auto& window = std::get<Request::ChainResponseDecision>(chain.payload);
		CHECK(window.length == 1);
		REQUIRE(window.candidates.size() == 1);
		CHECK(window.candidates.front().source == response);
		CHECK(window.candidates.front().effect.code == trap);
		SUBCASE("在连锁询问时关闭")
		{
			CHECK(session.pending()->id == chain.id);
		}
		SUBCASE("发动响应")
		{
			REQUIRE(session.reply(defender, chain.id, {0}).value() == Status::WAITING);
			CHECK_FALSE(session.reply(defender, chain.id, {0}).has_value());
			const auto target = verify_pending(defender, 2, 2);
			CHECK_FALSE(session.reply(defender, target.id, {}).has_value());
			const auto& selection = std::get<Request::CardSelectionDecision>(target.payload);
			CHECK(selection.min == 1);
			CHECK(selection.max == 1);
			CHECK(selection.candidates == std::vector{removed, remaining});
			CHECK(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates == selection.candidates);

			REQUIRE(session.reply(defender, target.id, {0}).value() == Status::WAITING);
			const auto replay = verify_pending(attacker, 3, 3);
			CHECK_FALSE(session.reply(attacker, replay.id, {}).has_value());
			const auto& choices = std::get<Request::AttackReplayDecision>(replay.payload);
			CHECK(choices.attacker == source);
			REQUIRE(choices.candidates.size() == 3);
			CHECK(std::holds_alternative<execution::CancelAttack>(choices.candidates[0]));
			CHECK(std::holds_alternative<execution::DirectAttack>(choices.candidates[1]));
			CHECK(std::get<flow::Handle>(choices.candidates[2]) == remaining);
			const auto visible = session.pending_view(attacker_view).value().value();
			const auto& options = std::get<flow::PlayerDecisionView::AttackReplayDecision>(visible.payload);
			CHECK(visible.id == replay.id);
			REQUIRE(options.candidates.size() == 3);
			CHECK(std::holds_alternative<execution::CancelAttack>(options.candidates[0]));
			CHECK(std::holds_alternative<execution::DirectAttack>(options.candidates[1]));
			CHECK(std::get<flow::PlayerDecisionView::CardLocation>(options.candidates[2]).column == second.column);
			SUBCASE("在卷回询问时关闭")
			{
				CHECK(session.pending()->id == replay.id);
			}
			SUBCASE("完成卷回")
			{
				std::size_t answer = 0;
				SUBCASE("放弃")
				{
					answer = 0;
				}
				SUBCASE("直击")
				{
					answer = 1;
				}
				SUBCASE("重选怪兽")
				{
					answer = 2;
				}
				REQUIRE(session.reply(attacker, replay.id, {answer}).value() == Status::IDLE);
				CHECK_FALSE(session.reply(attacker, replay.id, {answer}).has_value());
				CHECK_FALSE(session.pending().has_value());
				CHECK_FALSE(session.start(attack).has_value());
				// 先前复制的请求在所有底层执行帧释放后仍可独立读取。
				CHECK(selection.candidates.front() == removed);
				CHECK(window.candidates.front().source == response);

				REQUIRE(baseline.restore(setup).has_value());
				selector.chain_accepts = 1;
				selector.replay_index = answer;
				REQUIRE(baseline.declare_attack(*baseline.handles().resolve(source), *baseline.handles().resolve(removed)).has_value());
				CHECK(session.hash() == baseline.hash());
				const auto actual = session.snapshot().value();
				const auto expected = baseline.snapshot();
				constexpr std::array life{7500, 6500, 7000};
				CHECK(actual.state.player_boards[0].life_points == life[answer]);
				CHECK(actual.state.player_boards[1].life_points == (answer == 0 ? 8000 : 8100));
				CHECK(actual.random_sequence != setup.random_sequence);
				CHECK(actual.random_sequence == expected.random_sequence);
				CHECK(actual.state.player_boards[0].deck_zones == expected.state.player_boards[0].deck_zones);
			}
		}
	}
}

TEST_CASE("flow::DuelSession 初始化、查询目录并提交通用动作")
{
	using Status = flow::DuelSession::Status;
	Fixture fixture{};
	flow::DuelConfig config{};
	config.seed = 42;
	for (auto& deck: config.decks)
	{
		deck.assign(12, plain_monster);
	}
	flow::DuelSession session{90, fixture.cards(), config};
	flow::PlayerViewBuilder builder{domain::Player::FIRST};

	const auto uninitialized = session.player_view(builder);
	REQUIRE_FALSE(uninitialized.has_value());
	CHECK(uninitialized.error().reason == domain::RejectReason::NOT_INITIALIZED);
	const auto uninitialized_question = session.pending_view(builder);
	REQUIRE_FALSE(uninitialized_question.has_value());
	CHECK(uninitialized_question.error().reason == domain::RejectReason::NOT_INITIALIZED);
	CHECK_FALSE(session.catalog().has_value());
	CHECK_FALSE(session.expand(flow::CatalogAction::ADVANCE_PHASE).has_value());
	CHECK_FALSE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).has_value());
	REQUIRE(session.initialize().has_value());
	CHECK_FALSE(session.pending_view(builder).value().has_value());
	CHECK(session.initialize().error().reason == domain::RejectReason::ALREADY_PERFORMED);
	const auto catalog = session.catalog();
	REQUIRE(catalog.has_value());
	CHECK(std::ranges::find(*catalog, flow::CatalogAction::ADVANCE_PHASE) != catalog->end());
	const auto actions = session.expand(flow::CatalogAction::NORMAL_SUMMON);
	REQUIRE(actions.has_value());
	CHECK_FALSE(actions->empty());

	const auto snapshot = session.snapshot();
	REQUIRE(snapshot.has_value());
	const auto advance = session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}});
	REQUIRE(advance.has_value());
	if (*advance == Status::WAITING)
	{
		const auto pending = session.pending();
		REQUIRE(pending.has_value());
		CHECK_FALSE(session.catalog().has_value());
		CHECK_FALSE(session.expand(flow::CatalogAction::NORMAL_SUMMON).has_value());
		CHECK_FALSE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).has_value());
		CHECK_FALSE(session.restore(*snapshot).has_value());
		const auto result = session.reply(pending->player, pending->id, {});
		REQUIRE(result.has_value());
	}
	CHECK(session.catalog().has_value());
}

TEST_CASE("flow::DuelSession 在选择等待期间提供有序展示记录")
{
	using Status = flow::DuelSession::Status;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.seed = 23;
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel baseline{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);

	auto snapshot = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	REQUIRE(hand.size() >= 3);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	snapshot.state.cards.at(spell).code = reveal_spell;

	flow::DuelSession session{71, fixture.cards(), config};
	REQUIRE(session.restore(snapshot).has_value());
	flow::PlayerViewBuilder first_builder{first};
	flow::PlayerViewBuilder second_builder{second};
	const auto initial = session.player_view(first_builder).value();
	const auto opposing = session.player_view(second_builder).value();
	const auto& visible_hand = find_zone(initial, first, domain::Zone::HAND).cards;
	CHECK(std::ranges::find(visible_hand, reveal_spell, &flow::PlayerView::Card::code) != visible_hand.end());
	CHECK(find_zone(opposing, first, domain::Zone::HAND).count == hand.size());
	CHECK(find_zone(opposing, first, domain::Zone::HAND).cards.empty());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = reveal_spell, .index = 0}}}).value() == Status::WAITING);

	const auto selection = session.pending().value();
	REQUIRE(selection.player == first);
	REQUIRE(std::holds_alternative<flow::DecisionRequest::CardSelectionDecision>(selection.payload));

	SUBCASE("成功恢复快照后丢弃旧状态线尚未取出的展示")
	{
		REQUIRE(session.reply(first, selection.id, {0}).value() == Status::IDLE);
		REQUIRE(session.restore(snapshot).has_value());
		CHECK(session.take_disclosures().empty());
	}

	SUBCASE("等待时双方复用同一批展示,重复查询保留待答问题")
	{
		const auto before = session.hash();
		CHECK_FALSE(session.restore(snapshot).has_value());
		CHECK(session.player_view(first_builder).value().disclosures.empty());
		const auto prompt = session.pending_view(first_builder).value().value();
		const auto& options = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
		CHECK(prompt.id == selection.id);
		CHECK_FALSE(session.pending_view(second_builder).value().has_value());
		REQUIRE(options.candidates.size() == hand.size() - 1);
		for (std::size_t i = 0; i < options.candidates.size(); ++i)
		{
			const auto& location = options.candidates[i];
			CHECK(location.player == first);
			CHECK(location.zone == domain::Zone::HAND);
			CHECK(location.index == i);
			CHECK_FALSE(location.column.has_value());
		}
		const auto disclosures = session.take_disclosures();
		REQUIRE(disclosures.size() == 2);
		CHECK(disclosures.front().viewers.contains(first));
		CHECK(disclosures.front().viewers.contains(second));
		CHECK(disclosures.front().cards == std::vector<domain::CardCode>(hand.size() - 1, plain_monster));
		CHECK_FALSE(disclosures.back().viewers.contains(first));
		CHECK(disclosures.back().viewers.contains(second));
		CHECK(session.take_disclosures().empty());

		const auto own = session.player_view(first_builder, disclosures).value();
		const auto other = session.player_view(second_builder, disclosures).value();
		REQUIRE(own.disclosures.size() == 1);
		CHECK(own.disclosures.front().cards == disclosures.front().cards);
		REQUIRE(other.disclosures.size() == 2);
		CHECK(other.disclosures.front().viewers.contains(first));
		CHECK_FALSE(other.disclosures.back().viewers.contains(first));
		CHECK(other.disclosures.back().cards == disclosures.back().cards);
		CHECK(find_zone(own, first, domain::Zone::HAND).cards.size() == hand.size() - 1);
		CHECK(find_zone(own, second, domain::Zone::HAND).cards.empty());
		CHECK(find_zone(other, first, domain::Zone::HAND).cards.empty());
		CHECK_FALSE(find_zone(other, second, domain::Zone::HAND).cards.empty());
		CHECK(session.player_view(second_builder).value().disclosures.empty());
		CHECK(session.hash() == before);
		CHECK(session.pending().value().id == selection.id);
		CHECK(session.reply(first, selection.id, {0}).value() == Status::IDLE);
	}
}

TEST_CASE("flow::DuelSession 龙之灵庙的玩家检索顺序独立于牌序,答复对应同一实例")
{
	using Status = flow::DuelSession::Status;
	using Selection = flow::DecisionRequest::CardSelectionDecision;
	using Search = flow::PlayerDecisionView::DeckSelectionDecision;
	constexpr domain::CardCode shrine{41620959}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{shrine, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 4);
	const auto alternative_dragon = deck[2];
	const auto excluded_spell = deck[3];
	setup.state.cards.at(spell).code = shrine;
	setup.state.cards.at(alternative_dragon).code = alternative;
	setup.state.cards.at(excluded_spell).code = shrine;
	// 相同卡密按句柄区分,选择玩家列表中第一张白龙,即下标1
	auto copies = deck;
	std::erase(copies, alternative_dragon);
	std::erase(copies, excluded_spell);
	std::ranges::sort(copies);
	const auto selected_dragon = copies.front();
	const auto other_dragon = copies.back();
	bool send_effect_first = false;
	bool send_second = false;
	SUBCASE("选择指定白龙后放弃追加送墓") {}
	SUBCASE("反转牌序后仍选择同一张白龙")
	{
		std::ranges::reverse(deck);
	}
	SUBCASE("先送墓青眼亚白龙,没有第二次选择")
	{
		send_effect_first = true;
	}
	SUBCASE("继续送墓青眼亚白龙")
	{
		send_second = true;
	}
	flow::DuelSession session{74, *cards, config};
	flow::DuelSession authority{75, *cards, config};
	flow::PlayerViewBuilder builder{first};
	flow::PlayerViewBuilder opponent{domain::Player::SECOND};
	for (auto* duel: {&session, &authority})
	{
		REQUIRE(duel->restore(setup).has_value());
		REQUIRE(duel->start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = shrine, .index = 0}}}).value() == Status::WAITING);
	}
	const auto check_final = [&]()
	{
		const auto actual = session.snapshot().value();
		const auto expected = authority.snapshot().value();
		CHECK(session.hash() == authority.hash());
		CHECK(actual.random_sequence == expected.random_sequence);
		CHECK(actual.state.player_boards[0].deck_zones == expected.state.player_boards[0].deck_zones);
		CHECK_FALSE(session.pending_view(builder).value().has_value());
	};
	const auto request = authority.pending().value();
	const auto before = session.hash();
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto prompt = session.pending_view(builder).value().value();
	const auto& search = std::get<Search>(prompt.payload);
	CHECK(prompt.player == first);
	CHECK(search.min == 1);
	CHECK(search.max == 1);
	std::vector<domain::CardCode> expected_codes(deck.size() - 1, dragon);
	expected_codes.front() = alternative;
	REQUIRE(search.candidates == expected_codes);
	CHECK_FALSE(session.reply_view(domain::Player::SECOND, prompt.id, {0}).has_value());
	CHECK_FALSE(session.reply_view(first, request.id, {0}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {1, 1}).has_value());
	CHECK_FALSE(session.reply_view(first, prompt.id, {search.candidates.size()}).has_value());
	const auto repeated = session.pending_view(builder).value().value();
	CHECK(repeated.id == prompt.id);
	CHECK(std::get<Search>(repeated.payload).candidates == search.candidates);
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == prompt.id);

	// 权威请求中的实例下标仅在本次选择内有效
	const auto index_of = [](const Selection& selection, const flow::Handle handle) -> std::size_t
	{
		const auto found = std::ranges::find(selection.candidates, handle);
		REQUIRE(found != selection.candidates.end());
		return static_cast<std::size_t>(found - selection.candidates.begin());
	};
	const auto& selection = std::get<Selection>(request.payload);
	CHECK(std::get<Selection>(session.pending()->payload).candidates == selection.candidates);
	CHECK(selection.min == 1);
	CHECK(selection.max == 1);
	REQUIRE(selection.candidates.size() == deck.size() - 1);
	CHECK_FALSE(std::ranges::contains(selection.candidates, excluded_spell));
	CHECK(std::ranges::contains(selection.candidates, other_dragon));
	if (send_effect_first)
	{
		const auto index = index_of(selection, alternative_dragon);
		REQUIRE(authority.reply(first, request.id, {index}).value() == Status::IDLE);
		REQUIRE(session.reply_view(first, prompt.id, {0}).value() == Status::IDLE);
		check_final();
		CHECK_FALSE(session.pending().has_value());
		const auto final = session.snapshot().value();
		CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - 1);
		return;
	}

	const auto index = index_of(selection, selected_dragon);
	CAPTURE(index);
	REQUIRE(authority.reply(first, request.id, {index}).value() == Status::WAITING);
	REQUIRE(session.reply_view(first, prompt.id, {1}).value() == Status::WAITING);
	CHECK(session.hash() == authority.hash());
	const auto second = authority.pending().value();
	REQUIRE(second.id != request.id);
	const auto& next = std::get<Selection>(second.payload);
	CHECK(next.min == 0);
	CHECK(next.max == 1);
	CHECK(next.candidates.size() == selection.candidates.size() - 1);
	CHECK_FALSE(std::ranges::contains(next.candidates, selected_dragon));
	CHECK(std::ranges::contains(next.candidates, other_dragon));
	CHECK_FALSE(std::ranges::contains(next.candidates, excluded_spell));
	CHECK(std::get<Selection>(session.pending()->payload).candidates == next.candidates);
	CHECK_FALSE(session.reply_view(first, prompt.id, {0}).has_value());
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto second_view = session.pending_view(builder).value().value();
	REQUIRE(second_view.id != prompt.id);
	const auto& additional = std::get<Search>(second_view.payload);
	CHECK(additional.min == 0);
	CHECK(additional.max == 1);
	expected_codes.pop_back();
	CHECK(additional.candidates == expected_codes);
	CHECK(session.take_disclosures().empty());
	for (auto* viewer: {&builder, &opponent})
	{
		const auto view = session.player_view(*viewer).value();
		const auto& pile = find_zone(view, first, domain::Zone::DECK);
		CHECK(pile.count == deck.size() - 1);
		CHECK(pile.cards.empty());
		const auto& grave = find_zone(view, first, domain::Zone::GRAVEYARD).cards;
		REQUIRE(grave.size() == 1);
		CHECK(grave.front().code == dragon);
	}
	std::vector<std::size_t> answer;
	std::vector<std::size_t> view_answer;
	if (send_second)
	{
		answer.push_back(index_of(next, alternative_dragon));
		view_answer.push_back(0);
	}
	REQUIRE(authority.reply(first, second.id, std::move(answer)).value() == Status::IDLE);
	REQUIRE(session.reply_view(first, second_view.id, std::move(view_answer)).value() == Status::IDLE);
	CHECK_FALSE(session.reply_view(first, second_view.id, {}).has_value());
	check_final();
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(selected_dragon).placement) == domain::Zone::GRAVEYARD);
	CHECK(domain::zone_of(final.state.cards.at(other_dragon).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(alternative_dragon).placement) == (send_second ? domain::Zone::GRAVEYARD : domain::Zone::DECK));
	CHECK(final.state.player_boards[0].deck_zones.size() == deck.size() - (send_second ? 2 : 1));
}

TEST_CASE("flow::DuelSession 龙觉醒旋律允许选择两张同名卡,拒绝重复选择同一实例")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode melody{48800175}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{melody, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto spell = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	setup.state.cards.at(spell).code = melody;
	auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 3);
	std::ranges::sort(deck, std::greater{});
	setup.state.cards.at(deck.back()).code = alternative;
	flow::DuelSession session{77, *cards, config};
	flow::PlayerViewBuilder builder{first};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = melody, .index = 0}}}).value() == Status::WAITING);
	const auto cost = session.pending_view(builder).value().value();
	REQUIRE(session.reply_view(first, cost.id, {0}).value() == Status::WAITING);
	const auto prompt = session.pending_view(builder).value().value();
	const auto& search = std::get<flow::PlayerDecisionView::DeckSelectionDecision>(prompt.payload);
	REQUIRE(search.max == 2);
	REQUIRE(search.candidates.size() == deck.size());
	CHECK(search.candidates.front() == alternative);
	CHECK(search.candidates[1] == dragon);
	CHECK(search.candidates[2] == dragon);
	const auto before = session.hash();
	CHECK_FALSE(session.reply_view(first, prompt.id, {1, 1}).has_value());
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == prompt.id);
	REQUIRE(session.reply_view(first, prompt.id, {2, 1}).value() == Status::IDLE);
	const auto final = session.snapshot().value();
	CHECK(domain::zone_of(final.state.cards.at(deck.back()).placement) == domain::Zone::DECK);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 2]).placement) == domain::Zone::HAND);
	CHECK(domain::zone_of(final.state.cards.at(deck[deck.size() - 3]).placement) == domain::Zone::HAND);
}

TEST_CASE("flow::DuelSession 限定检索在弃牌前检查候选,仅向对手展示实际入手的卡")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode search_spell{70500073}, dragon{89631139}, alternative{38517737};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{search_spell, plain_monster, dragon, alternative});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	setup.state.cards.at(spell).code = search_spell;
	const auto& deck = setup.state.player_boards[0].deck_zones;
	REQUIRE(deck.size() >= 2);
	flow::DuelSession session{78, *cards, config};
	const flow::ActivateAction action{spell, {.code = search_spell, .index = 0}};

	SUBCASE("只有对方牌组有候选,己方无法发动")
	{
		REQUIRE(session.restore(setup).has_value());
		const auto before = session.hash();
		const auto entries = session.expand(flow::CatalogAction::ACTIVATE).value();
		CHECK(std::ranges::none_of(entries, &flow::CatalogEntry::available));
		CHECK_FALSE(session.start(flow::CatalogActionPayload{action}).has_value());
		CHECK_FALSE(session.pending().has_value());
		CHECK(session.hash() == before);
		CHECK(session.take_disclosures().empty());
	}

	SUBCASE("有候选时必须检索一至两张")
	{
		setup.state.cards.at(deck.front()).code = dragon;
		std::vector<domain::CardCode> candidates{dragon};
		std::vector<std::size_t> answer{0};
		std::vector<domain::CardCode> expected{dragon};
		SUBCASE("仅有一张候选") {}
		SUBCASE("两张候选")
		{
			setup.state.cards.at(deck.back()).code = alternative;
			candidates = {alternative, dragon};
			SUBCASE("只选一张") { answer = {1}; }
			SUBCASE("逆序选择两张")
			{
				answer = {1, 0};
				expected.push_back(alternative);
			}
		}
		REQUIRE(session.restore(setup).has_value());
		flow::PlayerViewBuilder owner{first};
		flow::PlayerViewBuilder opponent{domain::Player::SECOND};
		REQUIRE(session.start(flow::CatalogActionPayload{action}).value() == Status::WAITING);
		const auto cost = session.pending_view(owner).value().value();
		REQUIRE(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(cost.payload));
		CHECK(session.take_disclosures().empty());
		REQUIRE(session.reply_view(first, cost.id, {0}).value() == Status::WAITING);
		const auto prompt = session.pending_view(owner).value().value();
		const auto& search = std::get<flow::PlayerDecisionView::DeckSelectionDecision>(prompt.payload);
		CHECK(search.min == 1);
		CHECK(search.max == 2);
		CHECK(search.candidates == candidates);
		CHECK_FALSE(session.pending_view(opponent).value().has_value());
		const auto before = session.hash();
		CHECK_FALSE(session.reply_view(first, prompt.id, {}).has_value());
		CHECK(session.hash() == before);
		CHECK(session.pending().value().id == prompt.id);
		CHECK(session.take_disclosures().empty());
		REQUIRE(session.reply_view(first, prompt.id, std::move(answer)).value() == Status::IDLE);

		const auto disclosures = session.take_disclosures();
		REQUIRE(disclosures.size() == 1);
		CHECK(session.take_disclosures().empty());
		const auto own = session.player_view(owner, disclosures).value();
		const auto other = session.player_view(opponent, disclosures).value();
		CHECK(own.disclosures.empty());
		REQUIRE(other.disclosures.size() == 1);
		CHECK(other.disclosures.front().cards == expected);
		const auto& visible = find_zone(own, first, domain::Zone::HAND).cards;
		CHECK(visible.size() == hand.size() - 2 + expected.size());
		for (const auto code: expected)
		{
			CHECK(std::ranges::contains(visible, code, &flow::PlayerView::Card::code));
		}
		const auto& hidden = find_zone(other, first, domain::Zone::HAND);
		CHECK(hidden.count == visible.size());
		CHECK(hidden.cards.empty());
		CHECK(session.player_view(opponent).value().disclosures.empty());
	}
}

TEST_CASE("flow::DuelSession 诱发排序和一对一的混合区域选择仅允许权威答复")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode optional{70500060}, one_for_one{2295440}, stone{71039903};
	constexpr auto first = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, optional, quick_spell, one_for_one, stone});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, plain_monster);
	config.decks[1] = make_deck(10, plain_monster);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, first);
	const auto spell = baseline.handles().handle_of(hand.front()).value();
	const auto in_deck = setup.state.player_boards[0].deck_zones.front();
	auto code = quick_spell;
	SUBCASE("抽卡后选择诱发效果")
	{
		auto& watcher = setup.state.cards.at(baseline.handles().handle_of(hand.at(1)).value());
		watcher.code = optional;
		watcher.placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
	}
	SUBCASE("手牌和牌组混选,筛选后只剩牌组中的太古的白石")
	{
		code = one_for_one;
		setup.state.cards.at(in_deck).code = stone;
	}
	setup.state.cards.at(spell).code = code;
	flow::DuelSession session{76, *cards, config};
	flow::PlayerViewBuilder builder{first};
	flow::PlayerViewBuilder opponent{domain::Player::SECOND};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = code, .index = 0}}}).value() == Status::WAITING);
	if (code == one_for_one)
	{
		const auto cost = session.pending_view(builder).value().value();
		REQUIRE(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(cost.payload));
		REQUIRE(session.reply_view(first, cost.id, {0}).value() == Status::WAITING);
	}
	const auto request = session.pending().value();
	const auto before = session.hash();
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto result = session.pending_view(builder);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
	const auto rejected = session.reply_view(first, request.id, {0});
	REQUIRE_FALSE(rejected.has_value());
	CHECK(rejected.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == request.id);
	if (code == quick_spell)
	{
		const auto& triggers = std::get<flow::DecisionRequest::TriggerOrderDecision>(request.payload);
		REQUIRE(triggers.optional);
		CHECK(triggers.candidates.size() == 2);
		REQUIRE(session.reply(first, request.id, {}).value() == Status::IDLE);
		return;
	}
	const auto& selection = std::get<flow::DecisionRequest::CardSelectionDecision>(request.payload);
	REQUIRE(selection.candidates == std::vector{in_deck});
	REQUIRE(session.reply(first, request.id, {0}).value() == Status::WAITING);
	CHECK(std::holds_alternative<flow::DecisionRequest::MonsterLocationDecision>(session.pending()->payload));
}

TEST_CASE("flow::DuelSession 旋风选择对方两张盖卡,只公开结算破坏的那一张")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode cyclone{5318639}, raigeki{12580477}, dark_hole{53129443}, dragon{89631139};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr auto left = domain::FieldColumn::C2;
	constexpr auto right = domain::FieldColumn::C5;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{cyclone, raigeki, dark_hole, dragon});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto source = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	setup.state.cards.at(source).code = cyclone;
	const auto hand = hand_of(baseline, second);
	const auto set = [&](const std::size_t index, const domain::FieldColumn column, const domain::CardCode code)
	{
		const auto handle = baseline.handles().handle_of(hand.at(index)).value();
		auto& card = setup.state.cards.at(handle);
		card.code = code;
		card.placement = domain::SpellTrapPlacement{column, domain::Position::FACE_DOWN_DEFENSE};
	};
	auto left_code = raigeki;
	auto right_code = dark_hole;
	SUBCASE("右侧盖放黑洞") {}
	SUBCASE("交换两张盖卡身份")
	{
		std::swap(left_code, right_code);
	}
	set(0, left, left_code);
	set(1, right, right_code);
	flow::DuelSession session{73, *cards, config};
	flow::PlayerViewBuilder builder{first};
	flow::PlayerViewBuilder opponent{second};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::ActivateAction{source, {.code = cyclone, .index = 0}}}).value() == Status::WAITING);
	const auto before = session.hash();
	CHECK_FALSE(session.pending_view(opponent).value().has_value());
	const auto request = session.pending_view(builder).value().value();
	REQUIRE(request.player == first);
	const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(request.payload);
	CHECK(selection.min == 1);
	CHECK(selection.max == 1);
	REQUIRE(selection.candidates.size() == 2);
	const flow::PlayerDecisionView::CardLocation left_slot{second, domain::Zone::SPELL_TRAP, left, std::nullopt};
	const flow::PlayerDecisionView::CardLocation right_slot{second, domain::Zone::SPELL_TRAP, right, std::nullopt};
	CHECK(std::ranges::contains(selection.candidates, left_slot));
	const auto chosen = std::ranges::find(selection.candidates, right_slot);
	REQUIRE(chosen != selection.candidates.end());
	const auto index = static_cast<std::size_t>(chosen - selection.candidates.begin());
	const auto waiting = session.player_view(builder, session.take_disclosures()).value();
	CHECK(waiting.disclosures.empty());
	for (const auto column: {left, right})
	{
		const auto& slot = find_slot(waiting, second, domain::Zone::SPELL_TRAP, column);
		REQUIRE(slot.card.has_value());
		CHECK(slot.card->position == domain::Position::FACE_DOWN_DEFENSE);
		CHECK_FALSE(slot.card->code.has_value());
	}
	CHECK_FALSE(session.reply_view(second, request.id, {index}).has_value());
	// 重连后只凭当前玩家的待答视图,仍能以同一下标选择C5
	flow::PlayerViewBuilder reconnected{first};
	const auto repeated = session.pending_view(reconnected).value().value();
	CHECK(repeated.id == request.id);
	CHECK(std::get<flow::PlayerDecisionView::CardSelectionDecision>(repeated.payload).candidates == selection.candidates);
	CHECK(session.hash() == before);
	REQUIRE(session.reply_view(first, request.id, {index}).value() == Status::IDLE);
	CHECK_FALSE(session.pending_view(builder).value().has_value());
	const auto resolved = session.player_view(builder, session.take_disclosures()).value();
	CHECK(resolved.disclosures.empty());
	CHECK_FALSE(find_slot(resolved, second, domain::Zone::SPELL_TRAP, right).card.has_value());
	const auto& remaining = find_slot(resolved, second, domain::Zone::SPELL_TRAP, left).card;
	REQUIRE(remaining.has_value());
	CHECK_FALSE(remaining->code.has_value());
	const auto& graveyard = find_zone(resolved, second, domain::Zone::GRAVEYARD).cards;
	REQUIRE(graveyard.size() == 1);
	CHECK(graveyard.front().code == right_code);
}

TEST_CASE("flow::DuelSession 银龙的轰咆在响应、选对象、落点和表示形式之间恢复")
{
	using Status = flow::DuelSession::Status;
	using Request = flow::PlayerDecisionView;
	constexpr domain::CardCode cry{87025064}, dragon{89631139};
	constexpr auto defender = domain::Player::FIRST;
	constexpr auto attacker = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{cry, dragon});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	TestSelector selector{};
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto hand = hand_of(baseline, defender);
	const auto spell = baseline.handles().handle_of(hand.at(0)).value();
	const auto target = baseline.handles().handle_of(hand.at(1)).value();
	setup.state.cards.at(spell).code = cry;
	setup.state.cards.at(target).placement = domain::GraveyardPlacement{};
	REQUIRE(baseline.restore(setup).has_value());
	const domain::SpellTrapPlacement placement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(baseline.set_spell_trap(*baseline.handles().resolve(spell), placement).has_value());
	advance_to(baseline, domain::Phase::BATTLE);
	setup = baseline.snapshot();
	const auto source = baseline.handles().handle_of(hand_of(baseline, attacker).front()).value();
	setup.state.cards.at(source).placement = domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};

	flow::DuelSession session{1, *cards, config};
	REQUIRE(session.restore(setup).has_value());
	flow::PlayerViewBuilder defending{defender};
	flow::PlayerViewBuilder attacking{attacker};
	const auto observe = [&](const domain::Player player, const std::optional<domain::FieldColumn> summoned = std::nullopt)
	{
		const auto request = session.pending_view(player == defender ? defending : attacking).value().value();
		CHECK_FALSE(session.pending_view(player == defender ? attacking : defending).value().has_value());
		CHECK(request.player == player);
		const auto disclosures = session.take_disclosures();
		CHECK(disclosures.empty());
		for (auto* builder: {&defending, &attacking})
		{
			const auto view = session.player_view(*builder, disclosures).value();
			const auto& graveyard = find_zone(view, defender, domain::Zone::GRAVEYARD).cards;
			REQUIRE(graveyard.size() == 1);
			if (summoned)
			{
				CHECK(graveyard.front().code == cry);
				const auto& monster = find_slot(view, defender, domain::Zone::MONSTER, summoned).card;
				REQUIRE(monster.has_value());
				CHECK(monster->code == dragon);
				continue;
			}

			CHECK(graveyard.front().code == dragon);
			const auto& slot = find_slot(view, defender, domain::Zone::SPELL_TRAP, placement.column);
			REQUIRE(slot.card.has_value());
			if (std::holds_alternative<Request::ChainResponseDecision>(request.payload))
			{
				CHECK(slot.card->position == domain::Position::FACE_DOWN_DEFENSE);
				if (view.viewer == attacker)
				{
					CHECK_FALSE(slot.card->code.has_value());
				}
			}
			else
			{
				CHECK(slot.card->code == cry);
			}
		}
		return request;
	};
	REQUIRE(session.start({source, std::nullopt}).value() == Status::WAITING);
	const auto response = observe(defender);
	CHECK(std::get<flow::DecisionRequest::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == spell);
	const auto& response_choice = std::get<Request::ChainResponseDecision>(response.payload).candidates.at(0);
	const Request::CardLocation back_row{defender, domain::Zone::SPELL_TRAP, placement.column, std::nullopt};
	CHECK(response_choice.source == back_row);
	CHECK(response_choice.effect.code == cry);
	REQUIRE(session.reply_view(defender, response.id, {0}).value() == Status::WAITING);
	const auto selection = observe(defender);
	CHECK(std::get<flow::DecisionRequest::CardSelectionDecision>(session.pending()->payload).candidates == std::vector{target});
	const Request::CardLocation grave{defender, domain::Zone::GRAVEYARD, std::nullopt, 0};
	CHECK(std::get<Request::CardSelectionDecision>(selection.payload).candidates == std::vector{grave});
	REQUIRE(session.reply_view(defender, selection.id, {0}).value() == Status::WAITING);
	const auto location = observe(defender);
	CHECK(std::get<flow::DecisionRequest::MonsterLocationDecision>(session.pending()->payload).card == target);
	const auto& zones = std::get<Request::MonsterLocationDecision>(location.payload);
	CHECK(zones.card == grave);
	REQUIRE(zones.candidates.size() == domain::total_field_columns);
	CHECK_FALSE(session.reply_view(defender, location.id, {zones.candidates.size()}).has_value());
	REQUIRE(session.reply_view(defender, location.id, {0}).value() == Status::WAITING);
	const auto position = observe(defender);
	CHECK(std::get<flow::DecisionRequest::MonsterPositionDecision>(session.pending()->payload).card == target);
	const auto& positions = std::get<Request::MonsterPositionDecision>(position.payload);
	CHECK(positions.card == grave);
	REQUIRE(positions.candidates.size() == 2);
	CHECK_FALSE(session.reply_view(defender, location.id, {0}).has_value());
	CHECK_FALSE(session.reply_view(defender, position.id, {}).has_value());
	REQUIRE(session.reply_view(defender, position.id, {0}).value() == Status::WAITING);
	const auto replay = observe(attacker, zones.candidates.front().column);
	CHECK(std::get<flow::Handle>(std::get<flow::DecisionRequest::AttackReplayDecision>(session.pending()->payload).candidates.at(1)) == target);
	const auto& attack = std::get<Request::AttackReplayDecision>(replay.payload);
	const Request::CardLocation attacking_slot{attacker, domain::Zone::MONSTER, domain::FieldColumn::C1, std::nullopt};
	const Request::CardLocation summoned_slot{defender, domain::Zone::MONSTER, zones.candidates.front().column, std::nullopt};
	CHECK(attack.attacker == attacking_slot);
	const auto& choices = attack.candidates;
	REQUIRE(std::holds_alternative<execution::CancelAttack>(choices.at(0)));
	CHECK(std::get<Request::CardLocation>(choices.at(1)) == summoned_slot);
	REQUIRE(session.reply_view(attacker, replay.id, {0}).value() == Status::IDLE);
	CHECK_FALSE(session.pending_view(attacking).value().has_value());

	// 落点和表示形式来自不同的等待点,恢复后应同时作用于同一实例。
	const auto actual = session.snapshot().value();
	const auto& monster = std::get<domain::MonsterPlacement>(actual.state.cards.at(target).placement);
	CHECK(monster.column == zones.candidates.front().column);
	CHECK(monster.position == positions.candidates.front());
	REQUIRE(baseline.restore(setup).has_value());
	selector.chain_accepts = 1;
	selector.replay_index = 0;
	REQUIRE(baseline.declare_direct_attack(*baseline.handles().resolve(source)).has_value());
	CHECK(session.hash() == baseline.hash());
}

TEST_CASE("flow::DuelSession 月之书盖回后重连沿用视角记忆,恢复快照后显式重置")
{
	using Status = flow::DuelSession::Status;
	constexpr domain::CardCode moon{14087893};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr auto column = domain::FieldColumn::C3;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, moon});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.seed = 42;
	config.decks[0] = make_deck(12, plain_monster);
	config.decks[1] = make_deck(12, plain_monster);
	flow::Duel baseline{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(baseline.initialize().has_value());
	advance_to(baseline, domain::Phase::MAIN_1);
	auto setup = baseline.snapshot();
	const auto spell = baseline.handles().handle_of(hand_of(baseline, first).front()).value();
	const auto target = baseline.handles().handle_of(hand_of(baseline, second).front()).value();
	setup.state.cards.at(spell).code = moon;
	setup.state.cards.at(target).placement = domain::MonsterPlacement{column, domain::Position::FACE_UP_ATTACK};

	flow::DuelSession session{72, *cards, config};
	REQUIRE(session.restore(setup).has_value());
	flow::PlayerViewBuilder builder{first};
	const auto monster = [&]() -> flow::PlayerView::Card
	{
		const auto view = session.player_view(builder).value();
		return find_slot(view, second, domain::Zone::MONSTER, column).card.value();
	};
	CHECK(monster().code == plain_monster);
	REQUIRE(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = moon, .index = 0}}}).value() == Status::WAITING);
	const auto selection = session.pending().value();
	REQUIRE(std::get<flow::DecisionRequest::CardSelectionDecision>(selection.payload).candidates == std::vector{target});
	CHECK(monster().position == domain::Position::FACE_UP_ATTACK);
	REQUIRE(session.reply(first, selection.id, {0}).value() == Status::IDLE);
	const auto covered = monster();
	CHECK(covered.position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK(covered.code == plain_monster);
	// 同局重连时,用原构建器重新生成视图。
	CHECK(monster().code == plain_monster);

	const auto snapshot = session.snapshot().value();
	REQUIRE(session.restore(snapshot).has_value());
	builder.reset();
	const auto restored = monster();
	CHECK(restored.position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK_FALSE(restored.code.has_value());
}

TEST_CASE("flow::PlayerViewBuilder 按双方视角过滤身份并跟踪场上已知卡")
{
	const Fixture fixture{};
	TestSelector selector{};
	flow::DuelConfig config{};
	config.decks[std::to_underlying(domain::Player::FIRST)] = make_deck(10, plain_monster);
	config.decks[std::to_underlying(domain::Player::SECOND)] = make_deck(10, ignition_monster);
	config.seed = 1234;
	flow::Duel duel{fixture.cards(), execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());

	flow::PlayerViewBuilder first_view{domain::Player::FIRST};
	flow::PlayerViewBuilder second_view{domain::Player::SECOND};
	const auto first = first_view.build(duel);

	CHECK(first.viewer == domain::Player::FIRST);
	CHECK(first.initialized);
	CHECK(first.life_points == std::array<std::int32_t, 2>{8000, 8000});
	CHECK(first.field.size() == 24);
	CHECK_FALSE(find_slot(first, domain::Player::FIRST, domain::Zone::MONSTER, domain::FieldColumn::C1).card.has_value());
	CHECK_FALSE(find_slot(first, domain::Player::SECOND, domain::Zone::SPELL_TRAP, domain::FieldColumn::C5).card.has_value());
	CHECK_FALSE(find_slot(first, std::nullopt, domain::Zone::EXTRA_MONSTER, domain::FieldColumn::EX1).card.has_value());
	CHECK_FALSE(find_slot(first, domain::Player::FIRST, domain::Zone::FIELD_SPELL, std::nullopt).card.has_value());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::HAND).cards.size() == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::HAND).cards.empty());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::DECK).cards.empty());
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::DECK).count == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::DECK).count == 5);
	CHECK(find_zone(first, domain::Player::SECOND, domain::Zone::HAND).count == 5);
	CHECK(find_zone(first, domain::Player::FIRST, domain::Zone::HAND).cards.front().code == plain_monster);

	const auto opponent_hand = hand_of(duel, domain::Player::SECOND);
	const auto field_handle = duel.handles().handle_of(opponent_hand.front());
	REQUIRE(field_handle.has_value());
	auto snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK};
	REQUIRE(duel.restore(snapshot).has_value());

	const auto first_after_reveal = first_view.build(duel);
	const auto second_after_reveal = second_view.build(duel);
	const auto& revealed_slot = find_slot(first_after_reveal, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(revealed_slot.card.has_value());
	CHECK(revealed_slot.card->code == ignition_monster);
	CHECK(find_slot(second_after_reveal, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card->code == ignition_monster);

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto still_known = first_view.build(duel);
	const auto& still_known_slot = find_slot(still_known, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(still_known_slot.card.has_value());
	CHECK(still_known_slot.card->position == domain::Position::FACE_DOWN_DEFENSE);
	CHECK(still_known_slot.card->code == ignition_monster);

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).move_provenance.placement = domain::MonsterPlacement{.column = domain::FieldColumn::C4, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto moved_away_and_back = first_view.build(duel);
	const auto& returned_same_slot = find_slot(moved_away_and_back, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3);
	REQUIRE(returned_same_slot.card.has_value());
	CHECK_FALSE(returned_same_slot.card->code.has_value());

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C4, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto changed_slot = first_view.build(duel);
	const auto& changed_slot_card = find_slot(changed_slot, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C4).card;
	REQUIRE(changed_slot_card.has_value());
	CHECK_FALSE(changed_slot_card->code.has_value());

	snapshot = duel.snapshot();
	snapshot.state.cards.at(*field_handle).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto returned_slot = first_view.build(duel);
	const auto& returned_slot_card = find_slot(returned_slot, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card;
	REQUIRE(returned_slot_card.has_value());
	CHECK_FALSE(returned_slot_card->code.has_value());

	const auto first_hand = hand_of(duel, domain::Player::FIRST);
	const auto grave_handle = duel.handles().handle_of(first_hand.front());
	const auto banished_handle = duel.handles().handle_of(first_hand.back());
	REQUIRE(grave_handle.has_value());
	REQUIRE(banished_handle.has_value());
	snapshot = duel.snapshot();
	snapshot.state.cards.at(*grave_handle).placement = domain::GraveyardPlacement{.index = 0};
	snapshot.state.cards.at(*banished_handle).placement = domain::BanishedPlacement{.index = 0, .position = domain::Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(snapshot).has_value());

	const auto public_piles = first_view.build(duel);
	const auto opposing_public_piles = second_view.build(duel);
	CHECK(find_zone(public_piles, domain::Player::FIRST, domain::Zone::GRAVEYARD).cards.front().code == plain_monster);
	CHECK(find_zone(opposing_public_piles, domain::Player::FIRST, domain::Zone::GRAVEYARD).cards.front().code == plain_monster);
	CHECK(find_zone(public_piles, domain::Player::FIRST, domain::Zone::BANISHED).cards.front().code == plain_monster);
	CHECK_FALSE(find_zone(opposing_public_piles, domain::Player::FIRST, domain::Zone::BANISHED).cards.front().code.has_value());

	const execution::Disclosure disclosure{.viewers = {domain::Player::SECOND}, .cards = {plain_monster, ignition_monster}};
	CHECK(first_view.build(duel, std::span{&disclosure, 1}).disclosures.empty());
	const auto received = second_view.build(duel, std::span{&disclosure, 1});
	REQUIRE(received.disclosures.size() == 1);
	CHECK(received.disclosures.front().cards == std::vector<domain::CardCode>{plain_monster, ignition_monster});

	first_view.reset();
	const auto reset_view = first_view.build(duel);
	const auto& reset_slot_card = find_slot(reset_view, domain::Player::SECOND, domain::Zone::MONSTER, domain::FieldColumn::C3).card;
	REQUIRE(reset_slot_card.has_value());
	CHECK_FALSE(reset_slot_card->code.has_value());
}
