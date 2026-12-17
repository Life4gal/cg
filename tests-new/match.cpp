#include <algorithm>
#include <array>
#include <variant>

#include <cg/flow/duel_session.hpp>

#include "support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using Status = flow::DuelSession::Status;
	using Action = flow::CatalogAction;
	using View = flow::PlayerActionView;
}

TEST_CASE("flow::Match 从初始化经目录和玩家答复推进到终局,按权威输入逐步重放")
{
	constexpr domain::CardCode reveal{70500072}, monster{70500001};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reveal, monster});
	REQUIRE(cards.has_value());
	flow::DuelConfig config{};
	config.seed = 42;
	config.life_points = 1000;
	config.decks[0].assign(10, reveal);
	config.decks[1].assign(10, monster);
	flow::DuelSession live{1, *cards, config};
	flow::DuelSession replay{2, *cards, config};
	flow::PlayerViewBuilder first{domain::Player::FIRST};
	flow::PlayerViewBuilder second{domain::Player::SECOND};

	// 在同一推进边界刷新双方视图,同时检查独立会话的重放进度。
	const auto observe = [&](const Status status, const Status replay_status)
	{
		REQUIRE(status == replay_status);
		CHECK(live.hash() == replay.hash());
		const auto batch = live.take_disclosures();
		CHECK(replay.take_disclosures().size() == batch.size());
		const auto left = live.player_view(first, batch).value();
		const auto right = live.player_view(second, batch).value();
		CHECK(left.turn_player == right.turn_player);
		CHECK(left.phase == right.phase);
		CHECK(left.life_points == right.life_points);
		CHECK(left.outcome.has_value() == (status == Status::FINISHED));
		CHECK(right.outcome.has_value() == (status == Status::FINISHED));
		if (status == Status::WAITING)
		{
			CHECK(left.disclosures.size() == 1);
			CHECK(right.disclosures.size() == 2);
			CHECK_FALSE(live.catalog().has_value());
			CHECK_FALSE(live.snapshot().has_value());
		}
		else
		{
			CHECK(batch.empty());
			CHECK_FALSE(live.pending().has_value());
		}
		if (status == Status::FINISHED)
		{
			for (const auto* view: {&left, &right})
			{
				REQUIRE(view->outcome.has_value());
				CHECK(view->outcome->winner == domain::Player::SECOND);
				CHECK(view->outcome->reason == domain::WinReason::LIFE_POINTS);
				CHECK(view->life_points[0] == 0);
			}
		}
	};
	const auto start = [&](const Action kind, const Status expected = Status::IDLE)
	{
		CAPTURE(kind);
		const auto& actor = live.player_view(first).value().turn_player == first.viewer() ? first : second;
		const auto& opponent = actor.viewer() == first.viewer() ? second : first;
		const auto view = live.expand_view(actor, kind).value().value();
		CHECK(view.player == actor.viewer());
		CHECK(view.id.action == kind);
		CHECK_FALSE(live.expand_view(opponent, kind).value().has_value());
		REQUIRE_FALSE(view.candidates.empty());
		if (kind == Action::ACTIVATE)
		{
			const auto& activate = std::get<View::Activate>(view.candidates.front());
			CHECK(activate.card.zone == domain::Zone::HAND);
			CHECK(activate.card.index == 0);
			CHECK(activate.effect.code == reveal);
		}
		if (kind == Action::DECLARE_ATTACK)
		{
			const auto& attack = std::get<View::DeclareAttack>(view.candidates.front());
			CHECK(attack.attacker.player == second.viewer());
			CHECK_FALSE(attack.target.has_value());
		}
		const auto status = live.start_view(actor.viewer(), view.id, 0).value();
		REQUIRE(status == expected);
		const auto entries = replay.expand(kind).value();
		const auto entry = std::ranges::find(entries, true, &flow::CatalogEntry::available);
		REQUIRE(entry != entries.end());
		REQUIRE(flow::catalog_action_of(entry->action) == kind);
		observe(status, replay.start(entry->action).value());
	};

	const auto initial = live.initialize().value();
	REQUIRE(initial == Status::IDLE);
	observe(initial, replay.initialize().value());
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::ACTIVATE, Status::WAITING);
	const auto prompt = live.pending_view(first).value().value();
	CHECK_FALSE(live.pending_view(second).value().has_value());
	const auto& selection = std::get<flow::PlayerDecisionView::CardSelectionDecision>(prompt.payload);
	REQUIRE_FALSE(selection.candidates.empty());
	const auto request = replay.pending().value();
	REQUIRE(request.player == prompt.player);
	CHECK(request.id != prompt.id);
	// 普通手牌选择的玩家下标与权威下标一致,重放使用本局请求编号。
	const auto resolved = live.reply_view(first.viewer(), prompt.id, {0}).value();
	REQUIRE(resolved == Status::IDLE);
	observe(resolved, replay.reply(request.player, request.id, {0}).value());
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	REQUIRE(live.player_view(second).value().turn_player == domain::Player::SECOND);
	start(Action::ADVANCE_PHASE);
	start(Action::ADVANCE_PHASE);
	start(Action::NORMAL_SUMMON);
	start(Action::ADVANCE_PHASE);
	start(Action::DECLARE_ATTACK, Status::FINISHED);
	CHECK_FALSE(live.expand_view(second, Action::ADVANCE_PHASE).value().has_value());
	CHECK(replay.catalog().value().empty());
	CHECK(live.snapshot().value().random_sequence == replay.snapshot().value().random_sequence);
}

TEST_CASE("flow::Match 主动操作按局与空闲轮次校验,拒绝非法输入并保留当前决策")
{
	constexpr domain::CardCode spell{70500072};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spell}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, spell);
	}
	flow::DuelSession session{3, cards, config};
	flow::PlayerViewBuilder owner{domain::Player::FIRST};
	constexpr auto player = domain::Player::FIRST;
	CHECK(session.expand_view(owner, Action::ACTIVATE).error().reason == domain::RejectReason::NOT_INITIALIZED);
	REQUIRE(session.initialize().value() == Status::IDLE);
	const auto advance = session.expand_view(owner, Action::ADVANCE_PHASE).value().value();
	CHECK_FALSE(session.expand_view(owner, Action::ACTIVATE).value().has_value());
	REQUIRE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).value() == Status::IDLE);
	CHECK_FALSE(session.start_view(player, advance.id, 0).has_value());
	const auto next = session.expand_view(owner, Action::ADVANCE_PHASE).value().value();
	REQUIRE(session.start_view(player, next.id, 0).value() == Status::IDLE);
	const auto snapshot = session.snapshot().value();
	const auto before = session.expand_view(owner, Action::ACTIVATE).value().value();
	REQUIRE(session.restore(snapshot).has_value());
	owner.reset();
	const auto current = session.expand_view(owner, Action::ACTIVATE).value().value();
	CHECK(current.id != before.id);
	CHECK(current.candidates == before.candidates);
	const auto hash = session.hash();
	auto foreign = current.id;
	++foreign.session;
	CHECK_FALSE(session.start_view(player, foreign, 0).has_value());
	CHECK_FALSE(session.start_view(player, before.id, 0).has_value());
	CHECK_FALSE(session.start_view(domain::Player::SECOND, current.id, 0).has_value());
	CHECK_FALSE(session.start_view(player, current.id, current.candidates.size()).has_value());
	CHECK(session.hash() == hash);
	CHECK(session.expand_view(owner, Action::ACTIVATE).value().value() == current);
	REQUIRE(session.start_view(player, current.id, 0).value() == Status::WAITING);
	const auto prompt = session.pending_view(owner).value().value();
	CHECK_FALSE(session.expand_view(owner, Action::ADVANCE_PHASE).has_value());
	CHECK_FALSE(session.start_view(player, current.id, 0).has_value());
	CHECK(session.pending_view(owner).value().value().id == prompt.id);
	REQUIRE(session.reply_view(player, prompt.id, {0}).value() == Status::IDLE);
	CHECK_FALSE(session.start_view(player, current.id, 0).has_value());
	CHECK(session.expand_view(owner, Action::ACTIVATE).value().value().id != current.id);
}

TEST_CASE("flow::Match 玩家主动候选按手牌与场上位置提交,隐藏对手里侧身份")
{
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode monster{70500001}, tribute{70500006}, spell{70500004};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, tribute, spell}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, monster);
	}
	flow::DuelSession session{4, cards, config};
	flow::PlayerViewBuilder builder{first};
	REQUIRE(session.initialize().value() == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	std::vector<flow::Handle> hand;
	std::vector<flow::Handle> other;
	for (const auto& [handle, card]: setup.state.cards)
	{
		if (domain::zone_of(card.placement) == domain::Zone::HAND)
		{
			(card.owner == first ? hand : other).push_back(handle);
		}
	}
	REQUIRE(hand.size() == 5);
	REQUIRE_FALSE(other.empty());
	setup.state.cards.at(hand[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	setup.state.cards.at(hand[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	setup.state.cards.at(hand[2]).code = tribute;
	setup.state.cards.at(hand[3]).code = spell;
	setup.state.cards.at(other.front()).placement = domain::MonsterPlacement{Column::C4, Position::FACE_DOWN_DEFENSE};
	REQUIRE(session.restore(setup).has_value());
	const auto initial = session.player_view(builder).value();
	const auto zone = std::ranges::find_if(initial.zones, [](const flow::PlayerView::Zone& pile) noexcept -> bool
	{
		return pile.player == first && pile.zone == domain::Zone::HAND;
	});
	REQUIRE(zone != initial.zones.end());
	const auto submit = [&](const View& view, const std::size_t index)
	{
		REQUIRE(session.start_view(first, view.id, index).value() == Status::IDLE);
		return session.snapshot().value();
	};

	SUBCASE("盖放魔法卡,提交末项")
	{
		const auto view = session.expand_view(builder, Action::SET_SPELL_TRAP).value().value();
		REQUIRE(view.candidates.size() == 5);
		const auto& set = std::get<View::SetSpellTrap>(view.candidates.back());
		CHECK(zone->cards.at(set.card.index.value()).code == spell);
		CHECK(std::get<domain::SpellTrapPlacement>(set.placement).column == Column::C5);
		const auto final = submit(view, view.candidates.size() - 1);
		CHECK(final.state.cards.at(hand[3]).placement == set.placement);
	}

	SUBCASE("上级盖放,两只祭品包含里侧怪兽")
	{
		const auto view = session.expand_view(builder, Action::SET_SUMMON).value().value();
		const auto found = std::ranges::find_if(view.candidates, [](const View::Candidate& candidate) noexcept -> bool
		{
			const auto& summon = std::get<View::Summon>(candidate);
			return summon.tributes.size() == 2 && summon.column == Column::C5;
		});
		REQUIRE(found != view.candidates.end());
		const auto& summon = std::get<View::Summon>(*found);
		CHECK(zone->cards.at(summon.card.index.value()).code == tribute);
		CHECK(std::ranges::contains(summon.tributes, Column::C1, &flow::CardLocation::column));
		CHECK(std::ranges::contains(summon.tributes, Column::C2, &flow::CardLocation::column));
		const auto final = submit(view, static_cast<std::size_t>(found - view.candidates.begin()));
		CHECK(domain::zone_of(final.state.cards.at(hand[0]).placement) == domain::Zone::GRAVEYARD);
		CHECK(domain::zone_of(final.state.cards.at(hand[1]).placement) == domain::Zone::GRAVEYARD);
		CHECK(final.state.cards.at(hand[2]).placement == domain::Placement{domain::MonsterPlacement{Column::C5, Position::FACE_DOWN_DEFENSE}});
	}

	SUBCASE("过滤不可用项后反转召唤和改变表示形式")
	{
		const auto flip = session.expand_view(builder, Action::FLIP_SUMMON).value().value();
		const auto change = session.expand_view(builder, Action::CHANGE_POSITION).value().value();
		REQUIRE(flip.candidates.size() == 1);
		CHECK(std::get<View::FlipSummon>(flip.candidates.front()).card.column == Column::C2);
		REQUIRE(change.candidates.size() == 1);
		const auto& choice = std::get<View::ChangePosition>(change.candidates.front());
		CHECK(choice.card.column == Column::C1);
		CHECK(choice.position == Position::FACE_UP_DEFENSE);
		const auto changed = submit(change, 0);
		CHECK(std::get<domain::MonsterPlacement>(changed.state.cards.at(hand[0]).placement).position == choice.position);
		CHECK_FALSE(session.start_view(first, flip.id, 0).has_value());
		const auto flipped = submit(session.expand_view(builder, Action::FLIP_SUMMON).value().value(), 0);
		CHECK(std::get<domain::MonsterPlacement>(flipped.state.cards.at(hand[1]).placement).position == Position::FACE_UP_ATTACK);
	}

	SUBCASE("替换里侧目标身份后可见攻击候选相同")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
		REQUIRE(session.restore(setup).has_value());
		builder.reset();
		const auto original = session.expand_view(builder, Action::DECLARE_ATTACK).value().value();
		setup.state.cards.at(other.front()).code = tribute;
		REQUIRE(session.restore(setup).has_value());
		builder.reset();
		const auto view = session.expand_view(builder, Action::DECLARE_ATTACK).value().value();
		CHECK(view.candidates == original.candidates);
		REQUIRE(view.candidates.size() == 1);
		const auto& attack = std::get<View::DeclareAttack>(view.candidates.front());
		CHECK(attack.attacker.column == Column::C1);
		REQUIRE(attack.target.has_value());
		CHECK(attack.target->player == second);
		CHECK(attack.target->column == Column::C4);
		CHECK_FALSE(attack.target->index.has_value());
		const auto final = submit(view, 0);
		CHECK(final.state.player_boards[0].life_points == config.life_points - 1000);
	}
}
