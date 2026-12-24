#include <algorithm>
#include <array>

#include <cg/flow/match_record.hpp>
#include <cg/service/match_driver.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include "../support.hpp"
#include "session_checks.hpp"

namespace
{
	using namespace cg;
	using test::checked_status;
	using Status = flow::SessionStatus;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	using Action = flow::SpecialSummonAction;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode infinity{10443957}, nova{58069384}, cyber{70095154}, ufo{7602840}, antares{42391240}, judgment{41420027}, blue{89631139};

	[[nodiscard]] auto configuration() -> flow::DuelConfig
	{
		flow::DuelConfig config{};
		config.hand_size = 6;
		config.decks[0].assign(10, ufo);
		config.decks[1].assign(10, blue);
		config.extra_decks[0] = {nova, infinity, infinity};
		return config;
	}

	[[nodiscard]] auto prepare(flow::Snapshot& setup) -> flow::handles_type
	{
		setup.phase = domain::Phase::MAIN_1;
		auto own = setup.state.player_boards[0].selection_order;
		std::ranges::stable_partition(
			own,
			[&](const auto handle)
			{
				return domain::zone_of(setup.state.cards.at(handle).placement) == Zone::HAND;
			}
		);
		for (std::size_t index = 0; index < 5; ++index)
		{
			setup.state.cards.at(own[index]).placement = domain::MonsterPlacement{domain::field_columns[index], Position::FACE_UP_ATTACK};
		}
		return own;
	}

	[[nodiscard]] auto summon(const flow::Handle target, const domain::CardCode code, const std::size_t route, flow::handles_type materials, const Column column) -> Action
	{
		return {target, dsl::SummonProcedureRef{code, route}, Action::xyz_materials_type{std::move(materials)},
		        domain::RelativePlayer::SELF, domain::MonsterPlacement{column, Position::FACE_UP_ATTACK}};
	}
}

TEST_CASE("flow::Xyz 超量承接、召唤无效、归属和快照")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	constexpr domain::CardCode negate_only{70500080}, mandatory{70500078};
	const auto cards = environment.library.build(std::array{infinity, nova, cyber, ufo, blue, judgment, negate_only, mandatory}).value();
	const auto config = configuration();
	flow::MatchRecord record;
	flow::DuelSession session{78, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	const auto own = prepare(setup);
	auto& instances = setup.state.cards;
	const auto other = setup.state.player_boards[1].selection_order;
	instances.at(own[0]).code = cyber;
	instances.at(own[1]).code = cyber;
	instances.at(own[1]).owner = second;
	instances.at(own[2]).code = nova;
	const auto start = summon(own[6], nova, 0, {own[1], own[0]}, Column::C1);
	const auto overlay = summon(own[8], infinity, 1, {own[6]}, Column::C1);
	REQUIRE(session.restore(setup));
	const auto before = session.hash();
	const auto steps = record.steps.size();
	for (const auto& invalid: {
			     summon(own[6], nova, 0, {own[0], own[0]}, Column::C1),
			     summon(own[6], nova, 0, {own[0], own[2]}, Column::C1),
			     summon(own[6], nova, 1, {own[0], own[1]}, Column::C1),
			     summon(own[6], nova, 0, {own[0], own[1]}, Column::C4),
			     summon(own[7], infinity, 0, {own[2]}, Column::C3),
			     summon(own[7], infinity, 1, {own[0]}, Column::C1),
			     summon(own[7], infinity, 1, {own[2], own[2]}, Column::C3)})
	{
		CHECK_FALSE(session.start(invalid));
	}
	CHECK(session.hash() == before);
	CHECK(record.steps.size() == steps);

	REQUIRE(checked_status(session.start(start)) == Status::IDLE);
	const auto& saved = std::get<Action>(std::get<flow::DuelAction>(record.steps.back().input));
	CHECK(std::get<Action::xyz_materials_type>(saved.parameters).cards == flow::handles_type{own[0], own[1]});
	auto after = session.snapshot().value();
	CHECK(after.state.cards.at(own[6]).overlays == flow::handles_type{own[0], own[1]});
	for (const auto handle: {own[0], own[1]})
	{
		CHECK(domain::zone_of(after.state.cards.at(handle).placement) == Zone::OVERLAY);
		CHECK(after.state.cards.at(handle).generation > instances.at(handle).generation);
		CHECK_FALSE(std::ranges::contains(after.state.player_boards[0].selection_order, handle));
	}

	SUBCASE("拒绝孤儿、多宿主、自环、嵌套、重复和牌堆冲突,不破坏当前局面")
	{
		const auto hash = session.hash();
		for (int test = 0; test < 9; ++test)
		{
			CAPTURE(test);
			auto bad = after;
			auto& state = bad.state;
			auto& list = state.cards.at(own[6]).overlays;
			switch (test)
			{
				case 0:
					list.clear();
					break;
				case 1:
					state.cards.at(own[2]).overlays = {own[0]};
					break;
				case 2:
					list.push_back(own[6]);
					break;
				case 3:
					state.cards.at(own[0]).overlays = {own[1]};
					break;
				case 4:
					list.push_back(own[0]);
					break;
				case 5:
					state.player_boards[0].deck_zones.push_back(own[1]);
					break;
				case 6:
					state.player_boards[1].selection_order.push_back(own[1]);
					break;
				case 7:
					list.push_back(own[3]);
					break;
				case 8:
					state.cards.at(own[6]).placement = domain::GraveyardPlacement{};
					break;
			}
			CHECK_FALSE(session.restore(bad));
			CHECK(session.hash() == hash);
		}
	}
	SUBCASE("仅无效时宿主和全部素材规则送墓,素材必发一次")
	{
		auto& trap = after.state.cards.at(other[0]);
		trap.code = negate_only;
		trap.placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		after.state.cards.at(own[1]).code = mandatory;
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(overlay)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.limited_special_summons[0].empty());
		CHECK(result.state.player_boards[1].life_points == config.life_points + 100);
		for (const auto handle: {own[8], own[0], own[1], own[6]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::DESTROY));
		}
	}
	SUBCASE("上级召唤解放新星,附属卡按规则送墓并发动必发效果")
	{
		after.state.cards.at(own[0]).code = mandatory;
		REQUIRE(session.restore(after));
		const flow::NormalSummonAction tribute{own[5], Column::C1, {own[6]}, domain::NormalSummonType::SUMMON};
		REQUIRE(checked_status(session.start(tribute)) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.player_boards[0].life_points == config.life_points + 100);
		CHECK(result.state.cards.at(own[6]).move_provenance.reason.contains(domain::Reason::RELEASE));
		for (const auto handle: {own[0], own[1]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::RELEASE));
		}
	}
	SUBCASE("神宣破坏无限,素材只按规则清算一次,可再叠放")
	{
		auto& trap = after.state.cards.at(other[0]);
		trap.code = judgment;
		trap.placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(overlay)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.limited_special_summons[0].empty());
		CHECK(result.state.cards.at(own[8]).overlays.empty());
		CHECK(result.state.cards.at(own[8]).move_provenance.reason.contains(domain::Reason::DESTROY));
		for (const auto handle: {own[0], own[1], own[6]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.controller == card.owner);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::DESTROY));
			CHECK(std::ranges::count(result.state.player_boards[std::to_underlying(card.owner)].selection_order, handle) == 1);
		}
		REQUIRE(checked_status(session.start(summon(own[7], infinity, 1, {own[2]}, Column::C3))) == Status::IDLE);
	}
	SUBCASE("直接素材只有新星,承接两张同名电子龙,限次与检查点按实例核对")
	{
		REQUIRE(checked_status(session.start(overlay)) == Status::IDLE);
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		const auto& result = checkpoint.snapshot.state.cards;
		const auto& host = result.at(own[8]);
		CHECK(host.summon_record.method == domain::SummonMethod::XYZ);
		CHECK(host.summon_record.materials == flow::handles_type{own[6]});
		CHECK(host.overlays == flow::handles_type{own[0], own[1], own[6]});
		CHECK(result.at(own[6]).overlays.empty());
		CHECK(result.at(own[6]).summon_record.materials == flow::handles_type{own[0], own[1]});
		REQUIRE(session.restore(checkpoint.snapshot));
		CHECK_FALSE(session.start(summon(own[7], infinity, 1, {own[2]}, Column::C3)));
		REQUIRE(flow::MatchReplay::run(79, cards, record, &checkpoint));
		auto tampered = checkpoint;
		auto& list = tampered.snapshot.state.cards.at(own[8]).overlays;
		std::swap(list[0], list[1]);
		CHECK_FALSE(flow::MatchReplay::run(80, cards, record, &tampered));
	}
	SUBCASE("战斗破坏清算")
	{
		after.phase = domain::Phase::BATTLE;
		after.turn_player = second;
		after.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(flow::DeclareAttackAction{other[0], own[6]})) == Status::IDLE);
		const auto result = session.snapshot().value();
		for (const auto handle: {own[0], own[1], own[6]})
		{
			CHECK(domain::zone_of(result.state.cards.at(handle).placement) == Zone::GRAVEYARD);
		}
	}
	REQUIRE(flow::MatchReplay::run(81, cards, record).value()->hash() == session.hash());
}

TEST_CASE("client::Xyz 两套满场各46解,同名实例的路线、撤回、落点与权威端一致")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, antares, blue}).value();
	const auto config = configuration();
	service::MatchDriver driver{50, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	const auto own = prepare(setup);
	setup.state.cards.at(own[0]).code = nova;
	for (const auto last: {ufo, antares})
	{
		setup.state.cards.at(own[4]).code = last;
		auto solutions = 0;
		for (const auto [columns, mask]: std::array<std::pair<unsigned, unsigned>, 5>{{{1, 0x61}, {14, 0x6e}, {22, 0x76}, {26, 0x7a}, {28, 0x7c}}})
		{
			const auto update = driver.restore(setup).value();
			client::Session actor{50, first};
			REQUIRE(actor.apply(update.first));
			REQUIRE(actor.special_summon_candidates().size() == 2);
			REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 2}));
			REQUIRE(actor.special_summon_draft()->routes.size() == 2);
			REQUIRE_FALSE(actor.special_summon_draft()->route);
			REQUIRE(actor.select_route(1));
			REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C1, {}}));
			REQUIRE(actor.select_destination(domain::MonsterLocation{Column::C1}));
			REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
			if (columns != 1)
			{
				REQUIRE(actor.select_route(0));
				CHECK(actor.special_summon_draft()->selected.empty());
				CHECK_FALSE(actor.confirm());
				for (std::size_t index = 1; index < 5; ++index)
				{
					if (columns & (1u << index))
					{
						REQUIRE(actor.toggle_input({first, Zone::MONSTER, domain::field_columns[index], {}}));
					}
				}
				const auto last_selected = actor.special_summon_draft()->selected.back();
				REQUIRE(actor.undo());
				REQUIRE(actor.special_summon_draft()->candidates.size() == 2);
				REQUIRE(actor.toggle_input(last_selected));
				REQUIRE(actor.select_destination(actor.special_summon_draft()->destinations.front()));
				REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
			}
			const auto destinations = actor.special_summon_draft()->destinations;
			const auto request = actor.confirm().value();
			auto action = std::get<flow::action::SpecialSummon>(request.action);
			if (columns == 1)
			{
				auto occupied = action;
				occupied.placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
				const auto invalid = driver.start(first, request.id, occupied);
				REQUIRE_FALSE(invalid);
				const auto rejection = std::unexpected{service::PlayerError{invalid.error().reason}};
				REQUIRE(actor.resolve(request.request, rejection));
				CHECK(actor.special_summon_draft()->selected.size() == 1);
				REQUIRE(actor.select_destination(domain::ExtraMonsterLocation{Column::EX2}));
				REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
				const auto retry = actor.confirm().value();
				CHECK_FALSE(actor.resolve(request.request, rejection));
				REQUIRE(driver.start(first, retry.id, retry.action));
				CHECK_FALSE(driver.start(first, request.id, request.action));
				REQUIRE(actor.resolve(retry.request, {}));
			}
			for (const auto position: {Position::FACE_UP_ATTACK, Position::FACE_UP_DEFENSE})
			{
				for (auto index = 0uz; index < 7; ++index)
				{
					CAPTURE(columns);
					CAPTURE(index);
					if (index < 5)
					{
						action.placement = domain::MonsterPlacement{domain::field_columns[index], position};
					}
					else
					{
						action.placement = domain::ExtraMonsterPlacement{domain::extra_columns[index - 5], position};
					}
					const auto allowed = (mask & (1u << index)) != 0;
					CHECK(std::ranges::contains(destinations, domain::direct_location_of(action.placement)) == allowed);
					const auto reset = driver.restore(setup).value();
					const auto result = driver.start(first, reset.first.actions->id, action);
					REQUIRE(result.has_value() == allowed);
					if (result)
					{
						++solutions;
						const auto state = driver.snapshot().value();
						CHECK(state.state.cards.at(own[8]).overlays.size() == (columns == 1 ? 1 : 3));
						CHECK(domain::zone_of(state.state.cards.at(own[7]).placement) == Zone::EXTRA_DECK);
					}
				}
			}
		}
		CHECK(solutions == 46);
	}
}

TEST_CASE("state::Xyz 附属素材不占位,翻面和转移控制权保留,离场清算归还持有者")
{
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	auto& host = world.create_card(first, nova);
	auto& a = world.create_card(first, cyber);
	auto& b = world.create_card(second, cyber);
	modify.place(host, first, domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK});
	modify.place(a, first, domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK});
	modify.place(b, first, domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK});
	const state::CardRelation relation{a};
	CHECK_FALSE(modify.attach_overlays(host, {a, b, a}));
	CHECK_FALSE(modify.attach_overlays(host, {a, host}));
	CHECK(relation.related());
	CHECK(host.overlays().empty());
	REQUIRE(modify.attach_overlays(host, {a, b}));
	CHECK_FALSE(relation.related());
	CHECK(query.count_zone_card(first, Zone::MONSTER) == 1);
	CHECK(query.count_zone_card(first, Zone::EXTRA_MONSTER) == 0);
	CHECK(query.collect_zone_card(first, Zone::OVERLAY).empty());
	CHECK_FALSE(domain::is_bag_zone(a.placement()));
	CHECK_FALSE(domain::is_field_zone(a.placement()));
	CHECK_FALSE(domain::position_of(a.placement()));
	CHECK_FALSE(domain::column_of(a.placement()));
	CHECK_FALSE(modify.move_to_hand(a, {domain::Reason::EFFECT}));
	CHECK(state::zone_of(a) == Zone::OVERLAY);
	modify.change_position(host, Position::FACE_DOWN_DEFENSE);
	REQUIRE(host.overlays().size() == 2);
	REQUIRE(modify.move_to_monster(host, second, {domain::Reason::EFFECT}, {Column::C4, Position::FACE_UP_ATTACK}));
	REQUIRE(host.overlays().size() == 2);
	CHECK(host.controller() == second);
	SUBCASE("回额外")
	{
		REQUIRE(modify.move_to_extra_deck(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("回卡组")
	{
		REQUIRE(modify.move_to_deck_top(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("除外")
	{
		REQUIRE(modify.move_to_banished(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("解放")
	{
		REQUIRE(modify.move_to_graveyard(host, {domain::Reason::RELEASE}));
	}
	CHECK(host.overlays().empty());
	CHECK(state::zone_of(a) == Zone::GRAVEYARD);
	CHECK(state::zone_of(b) == Zone::GRAVEYARD);
	CHECK(a.controller() == first);
	CHECK(b.controller() == second);
	const auto generation = state::CardRelation{a};
	REQUIRE(modify.move_to_extra_deck(host, {domain::Reason::RULE}));
	CHECK(generation.related());
}

TEST_CASE("flow::Xyz 印刷与叠放两种先后顺序均成立,限次只封叠放")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue}).value();
	for (const bool overlay_first: {true, false})
	{
		const auto config = configuration();
		flow::MatchRecord record;
		flow::DuelSession session{90, cards, config, record};
		REQUIRE(checked_status(session.initialize()) == Status::IDLE);
		auto setup = session.snapshot().value();
		const auto own = prepare(setup);
		setup.state.cards.at(own[0]).code = nova;
		setup.state.cards.at(own[1]).code = nova;
		REQUIRE(session.restore(setup));
		const auto overlay = summon(own[7], infinity, 1, {own[0]}, Column::C1);
		const auto standard = summon(own[8], infinity, 0, {own[4], own[2], own[3]}, Column::C3);
		REQUIRE(checked_status(session.start(overlay_first ? overlay : standard)) == Status::IDLE);
		CHECK(session.snapshot()->limited_special_summons[0].size() == (overlay_first ? 1 : 0));
		flow::PlayerSession seat{session, first};
		const auto actions = seat.action_context().value();
		client::Session actor{90, first};
		REQUIRE(actor.apply({Status::IDLE, seat.view().value(), {}, actions}));
		REQUIRE(actor.special_summon_candidates().size() == 1);
		REQUIRE(actor.begin_special_summon(actor.special_summon_candidates().front()));
		const auto* draft = actor.special_summon_draft();
		REQUIRE(draft->route.has_value());
		CHECK(std::get<execution::XyzRequirement>(draft->routes[*draft->route].requirement).overlay != overlay_first);
		REQUIRE(checked_status(session.start(overlay_first ? standard : overlay)) == Status::IDLE);
		const auto after = session.snapshot().value();
		CHECK(after.limited_special_summons[0].size() == 1);
		CHECK(after.state.cards.at(own[8]).overlays == flow::handles_type{own[2], own[3], own[4]});
		CHECK(after.state.cards.at(own[7]).overlays == flow::handles_type{own[0]});
		CHECK(flow::MatchReplay::run(91, cards, record).value()->hash() == session.hash());
	}
}
