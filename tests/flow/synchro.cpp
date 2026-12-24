#include <algorithm>
#include <array>

#include <cg/flow/match_record.hpp>
#include <cg/service/match_driver.hpp>

#include "../support.hpp"
#include "session_checks.hpp"

namespace
{
	using namespace cg;
	using test::checked_status;
	using Status = flow::SessionStatus;
	using Request = flow::DecisionRequest;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	using Action = flow::SpecialSummonAction;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode star{44508094}, formula{50091196}, skull{70781052}, white{89631139};
	constexpr domain::CardCode stone{79814787}, jar{33508719}, cyber{70095154}, judgment{41420027}, reborn{83764718}, torrential{53582587};

	[[nodiscard]] auto configuration() -> flow::DuelConfig
	{
		flow::DuelConfig config{};
		for (auto& deck: config.decks)
		{
			deck.assign(12, white);
		}
		config.hand_size = 6;
		config.extra_decks[0] = {star, star};
		return config;
	}

	[[nodiscard]] auto hand_then_extra(const flow::Snapshot& setup, const domain::Player player) -> flow::handles_type
	{
		auto own = setup.state.player_boards[std::to_underlying(player)].selection_order;
		std::stable_partition(
			own.begin(),
			own.end(),
			[&](const auto handle)
			{
				return domain::zone_of(setup.state.cards.at(handle).placement) == Zone::HAND;
			}
		);
		return own;
	}
}

TEST_CASE("execution::Synchro 单组判定核对等级、数量和角色,不补选未提交的卡")
{
	using Slot = domain::AnyMonsterLocation;
	const Slot tuner = domain::ExtraMonsterLocation{Column::EX1};
	const Slot a = domain::MonsterLocation{Column::C2};
	const Slot b = domain::MonsterLocation{Column::C4};
	const Slot excluded = domain::ExtraMonsterLocation{Column::EX2};
	execution::SynchroRequirement rule{8, 2, 2, {{tuner, 2, true}, {a, 3, false}, {b, 3, false}}};
	CHECK(rule.accepts(std::array{tuner, a, b}));
	CHECK(rule.accepts(std::array{tuner, b, a}));
	CHECK_FALSE(rule.accepts(std::array{tuner, a, a}));
	CHECK_FALSE(rule.accepts(std::array{a, tuner, b}));
	CHECK_FALSE(rule.accepts(std::array{tuner, a, excluded}));
	CHECK_FALSE(rule.accepts(std::array{tuner, a}));
	rule.max_non_tuners = 1;
	CHECK_FALSE(rule.accepts(std::array{tuner, a, b}));
	rule.min_non_tuners = 1;
	CHECK_FALSE(rule.accepts(std::array{tuner, a, b}));
	rule.max_non_tuners.reset();
	for (const auto level: {2u, 4u})
	{
		rule.candidates.back().level = static_cast<execution::SynchroCandidate::level_type>(level);
		CHECK_FALSE(rule.accepts(std::array{tuner, a, b}));
	}
	rule.candidates.back().level = 0;
	rule.level = 5;
	CHECK_FALSE(rule.accepts(std::array{tuner, a, b}));
}

TEST_CASE("flow::Synchro 直接检查完整手续,成功时保留素材关系和额外格位")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, stone, jar, cyber, judgment, reborn, torrential}).value();
	const auto config = configuration();
	flow::MatchRecord record;
	flow::DuelSession session{101, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto& other = setup.state.player_boards[1].selection_order;
	auto& instances = setup.state.cards;
	REQUIRE(own.size() == 8);
	const auto target = own[7];
	REQUIRE(instances.at(target).code == star);
	instances.at(own[0]).code = formula;
	instances.at(own[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(own[1]).code = skull;
	instances.at(own[1]).placement = domain::MonsterPlacement{Column::C5, Position::FACE_UP_DEFENSE};
	instances.at(own[2]).code = skull;
	instances.at(own[3]).placement = domain::MonsterPlacement{Column::C4, Position::FACE_UP_ATTACK};
	instances.at(own[4]).code = reborn;
	const domain::ExtraMonsterPlacement placement{Column::EX2, Position::FACE_UP_DEFENSE};
	Action action{target, dsl::SummonProcedureRef{star, 0}, Action::synchro_materials_type{own[0], {own[1]}}, domain::RelativePlayer::SELF, placement};

	SUBCASE("拒绝错误来源、角色、素材、区域和表示,不改变局面或记录")
	{
		instances.at(other[0]).code = skull;
		instances.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		instances.at(own[5]).code = skull;
		instances.at(own[5]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		const auto before = session.hash();
		const auto steps = record.steps.size();
		for (const auto& materials: std::array{
				     Action::synchro_materials_type{own[1], {own[0]}},
				     Action::synchro_materials_type{own[0], {}},
				     Action::synchro_materials_type{own[0], {own[0]}},
				     Action::synchro_materials_type{own[0], {own[1], own[1]}},
				     Action::synchro_materials_type{own[0], {own[2]}},
				     Action::synchro_materials_type{own[0], {own[3]}},
				     Action::synchro_materials_type{own[0], {own[5]}},
				     Action::synchro_materials_type{own[0], {other[0]}},
				     Action::synchro_materials_type{own[0], {own[6]}}
		     })
		{
			auto bad = action;
			bad.parameters = materials;
			CHECK_FALSE(session.start(bad));
		}
		auto bad = action;
		bad.card = own[0];
		CHECK_FALSE(session.start(bad));
		bad = action;
		bad.route = dsl::SummonProcedureRef{formula, 0};
		CHECK_FALSE(session.start(bad));
		bad.route = dsl::SummonProcedureRef{star, 1};
		CHECK_FALSE(session.start(bad));
		bad = action;
		bad.parameters = Action::input_type{};
		CHECK_FALSE(session.start(bad));
		bad = action;
		bad.placement = domain::MonsterPlacement{Column::C4, Position::FACE_UP_ATTACK};
		CHECK_FALSE(session.start(bad));
		bad.placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_DOWN_DEFENSE};
		CHECK_FALSE(session.start(bad));
		CHECK(session.hash() == before);
		CHECK(record.steps.size() == steps);
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		CHECK(record.steps.size() == steps + 1);
	}
	SUBCASE("使用己方控制的对方怪兽,素材回到各自持有者墓地")
	{
		instances.at(own[1]).owner = second;
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		const auto snapshot = session.snapshot().value();
		const auto& material = snapshot.state.cards.at(own[1]);
		CHECK(domain::zone_of(material.placement) == Zone::GRAVEYARD);
		CHECK(material.controller == second);
		CHECK(snapshot.state.cards.at(own[0]).controller == first);
		CHECK(snapshot.state.cards.at(target).summon_record.materials == flow::handles_type{own[0], own[1]});
	}
	SUBCASE("额外区原格变更和反转,检查点不能用同名卡替换直接素材")
	{
		setup.normal_summoned = true;
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		CHECK(checkpoint.snapshot.normal_summoned);
		const auto& result = checkpoint.snapshot.state.cards;
		CHECK(domain::zone_of(result.at(own[6]).placement) == Zone::EXTRA_DECK);
		const auto& summoned = result.at(target);
		CHECK(summoned.placement == domain::Placement{placement});
		CHECK(summoned.summon_record.method == domain::SummonMethod::SYNCHRO);
		CHECK(summoned.summon_record.materials == flow::handles_type{own[0], own[1]});
		CHECK(domain::zone_of(summoned.summon_record.from) == Zone::EXTRA_DECK);
		CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		CHECK_FALSE(session.start(flow::ChangePositionAction{target, Position::FACE_UP_ATTACK}));
		auto later = checkpoint.snapshot;
		auto& monster = later.state.cards.at(target);
		monster.turn_flags = {};
		REQUIRE(session.restore(later));
		REQUIRE(checked_status(session.start(flow::ChangePositionAction{target, Position::FACE_UP_ATTACK})) == Status::IDLE);
		const domain::Placement attack{domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK}};
		CHECK(session.snapshot()->state.cards.at(target).placement == attack);
		monster.placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(later));
		REQUIRE(checked_status(session.start(flow::FlipSummonAction{target})) == Status::IDLE);
		CHECK(session.snapshot()->state.cards.at(target).placement == attack);
		CHECK(session.snapshot()->state.cards.at(own[3]).placement == instances.at(own[3]).placement);
		CHECK(flow::MatchReplay::run(102, cards, record, &checkpoint).value()->hash() == session.hash());
		auto tampered = checkpoint;
		tampered.snapshot.state.cards.at(target).summon_record.materials.back() = own[2];
		const auto mismatch = flow::MatchReplay::run(103, cards, record, &tampered);
		REQUIRE_FALSE(mismatch);
		CHECK(mismatch.error().reason == flow::MatchReplay::Mismatch::STATE);
	}
	SUBCASE("额外区怪兽参与战斗,同列主区独立")
	{
		action.placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK};
		instances.at(other[0]).placement = domain::MonsterPlacement{Column::C4, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		auto battle = session.snapshot().value();
		battle.phase = domain::Phase::BATTLE;
		SUBCASE("攻击")
		{
			REQUIRE(session.restore(battle));
			REQUIRE(checked_status(session.start(flow::DeclareAttackAction{target, other[0]})) == Status::IDLE);
		}
		SUBCASE("被攻击")
		{
			battle.turn_player = second;
			REQUIRE(session.restore(battle));
			REQUIRE(checked_status(session.start(flow::DeclareAttackAction{other[0], target})) == Status::IDLE);
		}
		CHECK(domain::zone_of(session.snapshot()->state.cards.at(target).placement) == Zone::GRAVEYARD);
		CHECK(session.snapshot()->state.cards.at(own[3]).placement == instances.at(own[3]).placement);
	}
	SUBCASE("己方占用共享格不阻止直接攻击,也不会引起卷回")
	{
		action.placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		auto battle = session.snapshot().value();
		battle.phase = domain::Phase::BATTLE;
		REQUIRE(session.restore(battle));
		REQUIRE(checked_status(session.start(flow::DeclareAttackAction{target, {}})) == Status::IDLE);
		CHECK(session.snapshot()->state.player_boards[1].life_points == 5500);
	}
	SUBCASE("白石、变形壶、电子龙按格位归一化,神宣处理后白石另开连锁")
	{
		instances.at(own[0]).code = stone;
		instances.at(own[1]).code = cyber;
		instances.at(own[3]).code = jar;
		action.parameters = Action::synchro_materials_type{own[0], {own[1], own[3]}};
		instances.at(other[0]).code = judgment;
		instances.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		const auto& saved = std::get<Action>(std::get<flow::DuelAction>(record.steps.back().input));
		const flow::handles_type ordered{own[0], own[3], own[1]};
		CHECK(std::get<Action::synchro_materials_type>(saved.parameters).non_tuners == flow::handles_type{own[3], own[1]});
		const auto pending = session.pending().value();
		CHECK(pending.player == second);
		CHECK(std::get<Request::ChainResponseDecision>(pending.payload).candidates.at(0).effect.code == judgment);
		bool negate = false;
		SUBCASE("放过") {}
		SUBCASE("无效")
		{
			negate = true;
		}
		REQUIRE(checked_status(session.reply(second, pending.id, negate ? flow::DuelSession::indices_type{0} : flow::DuelSession::indices_type{})) == Status::WAITING);
		REQUIRE(session.pending()->player == first);
		CHECK(std::holds_alternative<Request::CardSelectionDecision>(session.pending()->payload));
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::IDLE);
		const auto after = session.snapshot().value();
		CHECK_FALSE(after.normal_summoned);
		for (auto i = 0uz; i < ordered.size(); ++i)
		{
			const auto& card = after.state.cards.at(ordered[i]);
			CHECK(std::get<domain::GraveyardPlacement>(card.placement).index == i);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.move_provenance.reason == utility::EnumMask{domain::Reason::SYNCHRO});
		}
		const auto& summoned = after.state.cards.at(target);
		CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == !negate);
		if (!negate)
		{
			CHECK(summoned.summon_record.materials == ordered);
		}
	}
	SUBCASE("正规同调后被激流葬破坏可以苏生,神宣无效后不可以")
	{
		auto trap = judgment;
		SUBCASE("神宣") {}
		SUBCASE("激流葬")
		{
			trap = torrential;
		}
		instances.at(other[0]).code = trap;
		instances.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		CHECK(domain::zone_of(session.snapshot()->state.cards.at(target).placement) == Zone::GRAVEYARD);
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[4], {reborn, 0}})) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
		const auto choices = std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates;
		const auto found = std::ranges::find(choices, target);
		CHECK((found != choices.end()) == (trap == torrential));
		const auto index = found == choices.end() ? 0u : static_cast<std::size_t>(found - choices.begin());
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {index})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::IDLE);
	}
	CHECK(flow::MatchReplay::run(104, cards, record).value()->hash() == session.hash());
}

TEST_CASE("client::Synchro 两席满场落点逐格与权威请求对照")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white}).value();
	using Special = flow::action::SpecialSummon;
	using Location = domain::AnyMonsterLocation;
	for (const auto side: {first, second})
	{
		auto config = configuration();
		config.first = side;
		config.extra_decks[1] = {star, star};
		const auto opponent = domain::opponent_of(side);
		flow::MatchRecord record;
		service::MatchDriver driver{50, cards, config, record};
		REQUIRE(driver.initialize());
		auto setup = driver.snapshot().value();
		setup.phase = domain::Phase::MAIN_1;
		const auto own = hand_then_extra(setup, side);
		const auto other = hand_then_extra(setup, opponent);
		auto& instances = setup.state.cards;
		for (std::size_t i = 0; i < domain::field_columns.size(); ++i)
		{
			instances.at(own[i]).placement = domain::MonsterPlacement{domain::field_columns[i], Position::FACE_UP_ATTACK};
		}
		instances.at(own[5]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_DEFENSE};
		instances.at(own[4]).code = skull;
		const flow::CardLocation target{side, Zone::EXTRA_DECK, {}, 1};
		const flow::CardLocation skull_slot{side, Zone::MONSTER, Column::C5, {}};
		const Location shared = domain::ExtraMonsterLocation{Column::EX1};
		for (const auto mask: {0x11u, 0x70u, 0x30u})
		{
			CAPTURE(mask);
			instances.at(own[0]).code = mask == 0x11 ? formula : white;
			instances.at(own[5]).code = mask == 0x11 ? white : formula;
			if (mask == 0x30)
			{
				instances.at(other[0]).placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK};
			}
			const auto tuner = flow::CardLocation::monster(side, mask == 0x11 ? Location{domain::MonsterLocation{Column::C1}} : shared);
			const auto update = driver.restore(setup).value();
			const auto& active = side == first ? update.first : update.second;
			const auto& waiting = side == first ? update.second : update.first;
			CHECK_FALSE(waiting.actions);
			client::Session actor{50, side};
			REQUIRE(actor.apply(active));
			REQUIRE(actor.special_summon_candidates().size() == 2);
			const auto steps = record.steps.size();
			REQUIRE(actor.begin_special_summon(target));
			CHECK(actor.special_summon_draft()->candidates == flow::CardLocations{tuner});
			CHECK_FALSE(actor.toggle_input(skull_slot));
			REQUIRE(actor.toggle_input(tuner));
			CHECK(actor.special_summon_draft()->candidates == flow::CardLocations{skull_slot});
			REQUIRE(actor.toggle_input(skull_slot));
			REQUIRE(actor.toggle_input(tuner));
			CHECK(actor.special_summon_draft()->selected.empty());
			REQUIRE(actor.cancel());
			REQUIRE(actor.begin_special_summon(target));
			REQUIRE(actor.toggle_input(tuner));
			REQUIRE(actor.toggle_input(skull_slot));
			const auto destinations = actor.special_summon_draft()->destinations;
			REQUIRE_FALSE(destinations.empty());
			REQUIRE(actor.select_destination(destinations.back()));
			REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
			REQUIRE(actor.undo());
			REQUIRE(actor.undo());
			REQUIRE(actor.undo());
			CHECK(actor.special_summon_draft()->selected == flow::CardLocations{tuner});
			REQUIRE(actor.toggle_input(skull_slot));
			REQUIRE(actor.select_destination(destinations.back()));
			REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
			const auto request = actor.confirm().value();
			CHECK_FALSE(driver.start(opponent, request.id, request.action));
			auto invalid = std::get<Special>(request.action);
			invalid.placement = domain::MonsterPlacement{Column::C4, Position::FACE_UP_ATTACK};
			CHECK_FALSE(driver.start(side, request.id, invalid));
			CHECK(record.steps.size() == steps);
			REQUIRE(driver.start(side, request.id, request.action));
			CHECK(record.steps.size() == steps + 1);
			CHECK_FALSE(driver.start(side, request.id, request.action));
			CHECK(domain::zone_of(driver.snapshot()->state.cards.at(own[6]).placement) == Zone::EXTRA_DECK);
			CHECK(driver.snapshot()->state.cards.at(own[7]).summon_record.materials == flow::handles_type{mask == 0x11 ? own[0] : own[5], own[4]});

			// 低五位是主区,高两位是共享格。逐项提交所有区域、列、表示组合。
			for (const auto position: {Position::FACE_UP_ATTACK, Position::FACE_UP_DEFENSE})
			{
				for (auto i = 0uz; i < 7; ++i)
				{
					CAPTURE(i);
					auto action = std::get<Special>(request.action);
					if (i < 5)
					{
						action.placement = domain::MonsterPlacement{domain::field_columns[i], position};
					}
					else
					{
						action.placement = domain::ExtraMonsterPlacement{domain::extra_columns[i - 5], position};
					}
					const auto expected = (mask & (1u << i)) != 0;
					CHECK(std::ranges::contains(destinations, domain::direct_location_of(action.placement)) == expected);
					const auto reset = driver.restore(setup).value();
					const auto id = (side == first ? reset.first : reset.second).actions->id;
					CHECK(driver.start(side, id, action).has_value() == expected);
				}
			}
		}
	}
}

TEST_CASE("client::Synchro 固定前缀后只给出能补齐等级的下一张,同名实例分别选择")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, stone, jar, cyber}).value();
	const auto config = configuration();
	service::MatchDriver driver{51, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	auto& instances = setup.state.cards;
	constexpr std::array codes{stone, jar, jar, cyber, skull};
	for (auto i = 0uz; i < codes.size(); ++i)
	{
		instances.at(own[i]).code = codes[i];
		instances.at(own[i]).placement = domain::MonsterPlacement{domain::field_columns[i], Position::FACE_UP_ATTACK};
	}
	instances.at(own[5]).code = formula;
	instances.at(own[5]).placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_DEFENSE};
	const auto update = driver.restore(setup).value().first;
	client::Session actor{51, first};
	REQUIRE(actor.apply(update));
	const auto main = [](const Column column)
	{
		return flow::CardLocation{first, Zone::MONSTER, column, {}};
	};
	const auto one = main(Column::C1), left = main(Column::C2), right = main(Column::C3), five = main(Column::C4), six = main(Column::C5);
	const flow::CardLocation two{{}, Zone::EXTRA_MONSTER, Column::EX2, {}};
	const flow::CardLocation target{first, Zone::EXTRA_DECK, {}, 0};
	REQUIRE(actor.begin_special_summon(target));
	const auto* draft = actor.special_summon_draft();
	REQUIRE(actor.toggle_input(two));
	CHECK(draft->candidates == flow::CardLocations{six});
	REQUIRE(actor.undo());
	REQUIRE(actor.toggle_input(one));
	CHECK_FALSE(actor.toggle_input(six));
	CHECK_FALSE(actor.toggle_input(two));
	REQUIRE(actor.toggle_input(five));
	CHECK(draft->candidates == flow::CardLocations{left, right});
	REQUIRE(actor.toggle_input(right));
	CHECK_FALSE(draft->destinations.empty());
	REQUIRE(actor.toggle_input(five));
	CHECK(draft->candidates == flow::CardLocations{five});
	REQUIRE(actor.toggle_input(five));
	REQUIRE(actor.select_column(Column::C3));
	REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
	const auto request = actor.confirm().value();
	const auto started = driver.start(first, request.id, request.action).value();
	// 白石送墓后仍须完成正式的检索待答。
	const auto& question = started.first.pending.value().value();
	CHECK(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(question.payload));
	REQUIRE(driver.reply(first, question.id, {0}));
	const auto after = driver.snapshot().value();
	CHECK(after.state.cards.at(own[6]).summon_record.materials == flow::handles_type{own[0], own[2], own[3]});
	CHECK(domain::zone_of(after.state.cards.at(own[1]).placement) == Zone::MONSTER);

	// 对照相同席位的候选事实,仅改变非调整数量范围。
	auto limited = update;
	for (auto& route: limited.actions->special_summons)
	{
		std::get<execution::SynchroRequirement>(route.requirement).max_non_tuners = 1;
	}
	client::Session constrained{51, first};
	REQUIRE(constrained.apply(limited));
	REQUIRE(constrained.begin_special_summon(target));
	CHECK(constrained.special_summon_draft()->candidates == flow::CardLocations{two});
	for (auto& route: limited.actions->special_summons)
	{
		auto& requirement = std::get<execution::SynchroRequirement>(route.requirement);
		requirement.min_non_tuners = 3;
		requirement.max_non_tuners.reset();
	}
	client::Session impossible{51, first};
	REQUIRE(impossible.apply(limited));
	CHECK(impossible.special_summon_candidates().empty());
}

TEST_CASE("execution::Formula 必含调整或非调整时前缀搜索与完整组合一致")
{
	using Indices = execution::SynchroSelection::indices_type;
	execution::SynchroSelection selection
	{
			.requirement =
			{
					.level = 8,
					.min_non_tuners = 1,
					.max_non_tuners = 2,
					.candidates =
					{
							{domain::ExtraMonsterLocation{Column::EX1}, 2, true},
							{domain::MonsterLocation{Column::C1}, 1, true},
							{domain::MonsterLocation{Column::C2}, 3, false},
							{domain::MonsterLocation{Column::C3}, 3, false},
							{domain::MonsterLocation{Column::C4}, 4, false},
							{domain::MonsterLocation{Column::C5}, 6, false},
					},
			},
			.field = {},
			.required = 0
	};
	const std::array solutions{Indices{0, 5}, Indices{0, 2, 3}, Indices{0, 3, 2}, Indices{1, 2, 4}, Indices{1, 4, 2}, Indices{1, 3, 4}, Indices{1, 4, 3}};
	for (std::size_t required = 0; required < 6; ++required)
	{
		selection.required = required;
		for (std::size_t tuner = 0; tuner < 2; ++tuner)
		{
			for (std::size_t next = 0; next < 6; ++next)
			{
				const Indices prefix{tuner, next};
				const auto possible = std::ranges::any_of(
					solutions,
					[&](const auto& group)
					{
						return std::ranges::contains(group, required) && std::ranges::starts_with(group, prefix);
					}
				);
				CHECK(selection.can_finish(prefix) == possible);
			}
		}
		for (const auto& group: solutions)
		{
			CHECK(selection.accepts(group) == std::ranges::contains(group, required));
		}
	}
}

TEST_CASE("flow::Formula 连锁1清链后选材,同名实例、共享格、非法重试和神宣")
{
	using View = flow::PlayerDecisionView;
	using Indices = flow::DuelSession::indices_type;
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, judgment}).value();
	auto config = configuration();
	config.first = second;
	flow::MatchRecord record;
	flow::DuelSession duel{121, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto trap = hand_then_extra(setup, second).front();
	auto& instances = setup.state.cards;
	instances.at(trap).code = judgment;
	instances.at(trap).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	instances.at(own[0]).code = formula;
	instances.at(own[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(own[1]).code = skull;
	instances.at(own[1]).placement = domain::MonsterPlacement{Column::C5, Position::FACE_UP_ATTACK};
	instances.at(own[2]).code = skull;
	instances.at(own[2]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	for (const auto [index, column]: std::array{Column::C1, Column::C3, Column::C4} | std::views::enumerate)
	{
		instances.at(own[3 + index]).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
	}
	bool negate = false;
	SUBCASE("主要阶段1成功") {}
	SUBCASE("主要阶段2无效")
	{
		negate = true;
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::MAIN_2;
	}
	REQUIRE(duel.restore(setup));
	const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, duel.snapshot().value()};
	flow::PlayerSession actor{duel, first}, opponent{duel, second};
	REQUIRE(checked_status(duel.start(flow::AdvancePhaseAction{domain::Phase::END})) == Status::WAITING);
	CHECK(std::get<View::ChainResponseDecision>(actor.pending().value().value().payload).has_hint);
	REQUIRE(checked_status(actor.reply(duel.pending()->id, {0})) == Status::WAITING);
	REQUIRE_FALSE(opponent.pending().value());
	const auto extra = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
	REQUIRE(extra.candidates.size() == 2);
	const auto target = extra.candidates[1];
	const auto choice = std::get<View::CardSelectionDecision>(actor.pending().value().value().payload);
	CHECK(std::get<flow::CardLocation>(choice.candidates.at(1)).index == 1);
	REQUIRE(checked_status(actor.reply(duel.pending()->id, {1})) == Status::WAITING);
	const auto chosen_step = record.steps.size() - 1;
	const auto pending = duel.pending().value();
	const auto& materials = std::get<Request::SynchroMaterialDecision>(pending.payload);
	CHECK(materials.card == target);
	const auto& selection = materials.selection;
	const auto& candidates = selection.requirement.candidates;
	REQUIRE(candidates.size() == 3);
	const auto required = selection.required;
	CHECK(candidates.at(required).location == domain::AnyMonsterLocation{domain::ExtraMonsterLocation{Column::EX1}});
	CHECK(std::get<View::SynchroMaterialDecision>(actor.pending().value().value().payload).selection == selection);
	const auto index = [&](const Column column)
	{
		const domain::AnyMonsterLocation location = domain::MonsterLocation{column};
		return static_cast<std::size_t>(std::ranges::find(candidates, location, &execution::SynchroCandidate::location) - candidates.begin());
	};
	const auto a = index(Column::C5), b = index(Column::C2);
	const auto before = duel.hash();
	for (const auto& invalid: std::array{Indices{}, Indices{a, b}, Indices{required}, Indices{required, a, b}, Indices{required, required}, Indices{required, 99}, Indices{a, required}})
	{
		CHECK_FALSE(actor.reply(pending.id, invalid));
		CHECK(duel.pending()->id == pending.id);
		CHECK(duel.hash() == before);
		CHECK(record.steps.size() == chosen_step + 1);
	}
	CHECK_FALSE(opponent.reply(pending.id, {required, a}));
	REQUIRE(checked_status(actor.reply(pending.id, {required, a})) == Status::WAITING);
	CHECK_FALSE(actor.reply(pending.id, {required, a}));
	const auto slots = std::get<Request::MonsterLocationDecision>(duel.pending()->payload);
	CHECK(slots.candidates == Request::MonsterLocationDecision::candidates_type{
	      domain::MonsterLocation{Column::C5},
	      domain::ExtraMonsterLocation{Column::EX1},
	      domain::ExtraMonsterLocation{Column::EX2}});
	REQUIRE(checked_status(actor.reply(duel.pending()->id, {2})) == Status::WAITING);
	const auto location_step = record.steps.size() - 1;
	const auto position = std::get<View::MonsterPositionDecision>(actor.pending().value().value().payload);
	CHECK(position.candidates == std::vector{Position::FACE_UP_ATTACK, Position::FACE_UP_DEFENSE});
	REQUIRE(checked_status(actor.reply(duel.pending()->id, {1})) == Status::WAITING);
	REQUIRE(duel.pending()->player == second);
	CHECK(std::get<Request::ChainResponseDecision>(duel.pending()->payload).candidates.at(0).source == trap);
	REQUIRE(checked_status(opponent.reply(duel.pending()->id, negate ? Indices{0} : Indices{})) == Status::IDLE);
	const auto after = duel.snapshot().value();
	CHECK(after.phase == setup.phase);
	CHECK_FALSE(after.normal_summoned);
	const auto& summoned = after.state.cards.at(target);
	CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == !negate);
	CHECK(domain::zone_of(summoned.placement) == (negate ? Zone::GRAVEYARD : Zone::EXTRA_MONSTER));
	if (!negate)
	{
		CHECK(summoned.summon_record.method == domain::SummonMethod::SYNCHRO);
		CHECK(summoned.summon_record.materials == flow::handles_type{own[0], own[1]});
		CHECK(summoned.controller == first);
	}
	for (const auto handle: {own[0], own[1]})
	{
		CHECK(domain::zone_of(after.state.cards.at(handle).placement) == Zone::GRAVEYARD);
		CHECK(after.state.cards.at(handle).move_provenance.reason == utility::EnumMask{domain::Reason::SYNCHRO});
	}

	CHECK(flow::MatchReplay::run(122, cards, record).value()->hash() == duel.hash());
	CHECK(flow::MatchReplay::run(123, cards, record, &checkpoint).value()->hash() == duel.hash());
	for (const auto step: {chosen_step, location_step})
	{
		auto changed = record;
		std::get<flow::MatchRecord::Reply>(changed.steps[step].input).indices = {0};
		const auto replay = flow::MatchReplay::run(124, cards, changed);
		REQUIRE_FALSE(replay);
		// 格位答复由放置协程持有,选完表示真正落场时才改变权威状态
		CHECK(replay.error().step == (step == location_step ? step + 1 : step));
		CHECK(replay.error().reason == (step == location_step ? flow::MatchReplay::Mismatch::STATE : flow::MatchReplay::Mismatch::ORDER));
	}
}

TEST_CASE("flow::Formula 同链限次按来源实例分别计算,每环重查素材与额外实例")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, judgment}).value();
	auto config = configuration();
	config.first = second;
	bool spare = true;
	SUBCASE("两只各自使用一张星尘") {}
	SUBCASE("非调整用尽")
	{
		spare = false;
	}
	SUBCASE("额外怪兽用尽")
	{
		config.extra_decks[0].resize(1);
	}

	flow::MatchRecord record;
	flow::DuelSession duel{125, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto trap = hand_then_extra(setup, second).front();
	auto& instances = setup.state.cards;
	instances.at(trap).code = judgment;
	instances.at(trap).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	for (std::size_t i = 0; i < (spare ? 4uz : 3uz); ++i)
	{
		instances.at(own[i]).code = i % 2 ? skull : formula;
		instances.at(own[i]).placement = domain::MonsterPlacement{domain::field_columns[i], Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(setup));
	const auto answer = [&](const std::size_t index)
	{
		REQUIRE(duel.pending()->player == first);
		return checked_status(duel.reply(first, duel.pending()->id, {index}));
	};
	REQUIRE(checked_status(duel.start(flow::AdvancePhaseAction{domain::Phase::END})) == Status::WAITING);
	const auto opening = std::get<Request::ChainResponseDecision>(duel.pending()->payload);
	REQUIRE(opening.candidates.size() == 2);
	CHECK(opening.candidates.at(0).source == own[0]);
	REQUIRE(answer(0) == Status::WAITING);
	const auto next = std::get<Request::ChainResponseDecision>(duel.pending()->payload);
	REQUIRE(next.candidates.size() == 1);
	CHECK(next.candidates.front().source == own[2]);
	REQUIRE(answer(0) == Status::WAITING);

	const auto perform = [&](const std::size_t tuner, const Column column)
	{
		const auto extra = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
		const auto target = extra.candidates.back();
		REQUIRE(answer(extra.candidates.size() - 1) == Status::WAITING);
		const auto question = std::get<Request::SynchroMaterialDecision>(duel.pending()->payload);
		CHECK(question.card == target);
		const auto& selection = question.selection;
		const auto& candidates = selection.requirement.candidates;
		CHECK(domain::column_of(candidates.at(selection.required).location) == domain::field_columns[tuner]);
		const auto found = std::ranges::find(candidates, domain::AnyMonsterLocation{domain::MonsterLocation{column}}, &execution::SynchroCandidate::location);
		REQUIRE(found != candidates.end());
		const auto index = static_cast<std::size_t>(found - candidates.begin());
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {selection.required, index})) == Status::WAITING);
		REQUIRE(std::holds_alternative<Request::MonsterLocationDecision>(duel.pending()->payload));
		REQUIRE(answer(0) == Status::WAITING);
		REQUIRE(std::holds_alternative<Request::MonsterPositionDecision>(duel.pending()->payload));
		const auto status = answer(0);
		return std::pair{target, status};
	};

	const auto [earlier, status] = perform(2, Column::C2);
	const auto both = spare && config.extra_decks[0].size() == 2;
	if (both)
	{
		REQUIRE(status == Status::WAITING);
		const auto [later, waiting] = perform(0, Column::C4);
		CHECK(later != earlier);
		REQUIRE(waiting == Status::WAITING);
		REQUIRE(duel.pending()->player == second);
		CHECK(std::get<Request::ChainResponseDecision>(duel.pending()->payload).candidates.front().source == trap);
		REQUIRE(checked_status(duel.reply(second, duel.pending()->id, {})) == Status::IDLE);
		CHECK(duel.snapshot()->state.cards.at(later).summon_record.materials == flow::handles_type{own[0], own[3]});
	}
	else
	{
		CHECK(status == Status::IDLE);
		CHECK(domain::zone_of(duel.snapshot()->state.cards.at(own[0]).placement) == Zone::MONSTER);
	}
	CHECK(duel.snapshot()->state.cards.at(earlier).summon_record.materials == flow::handles_type{own[2], own[1]});
	CHECK(flow::MatchReplay::run(126, cards, record).value()->hash() == duel.hash());
}

TEST_CASE("flow::Formula 原链抽卡、神宣与素材必发和成功时选发")
{
	// 两张测试卡用不同的恢复量标识结果,分别模拟黑蔷薇龙的选发和三眼怪的必发时点
	constexpr domain::CardCode optional{70500077}, mandatory{70500078}, rock{13039848}, bottle{83968380};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{optional, mandatory, rock, formula, white, judgment, bottle}).value();
	auto config = configuration();
	config.first = second;
	config.extra_decks[0] = {optional};
	bool linked = false, negate = false;
	SUBCASE("连锁1放过神宣后可以选发") {}
	SUBCASE("召唤无效保留素材必发")
	{
		negate = true;
	}
	SUBCASE("连锁2出场后抽卡,没有神宣和选发")
	{
		linked = true;
	}

	flow::MatchRecord record;
	flow::DuelSession duel{127, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto other = hand_then_extra(setup, second);
	auto& instances = setup.state.cards;
	instances.at(other[0]).code = judgment;
	instances.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	if (linked)
	{
		instances.at(other[1]).code = bottle;
		instances.at(other[1]).placement = domain::SpellTrapPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	}
	for (const auto [i, code]: std::array{formula, mandatory, rock} | std::views::enumerate)
	{
		instances.at(own[i]).code = code;
		instances.at(own[i]).placement = domain::MonsterPlacement{domain::field_columns[i], Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(setup));
	const auto start = linked ? flow::DuelAction{flow::ActivateAction{other[1], {bottle, 0}}} : flow::DuelAction{flow::AdvancePhaseAction{domain::Phase::END}};
	REQUIRE(checked_status(duel.start(start)) == Status::WAITING);
	CHECK(std::get<Request::ChainResponseDecision>(duel.pending()->payload).length == (linked ? 1 : 0));
	using Indices = flow::DuelSession::indices_type;
	const auto answer = [&](Indices indices)
	{
		REQUIRE(duel.pending()->player == first);
		return checked_status(duel.reply(first, duel.pending()->id, std::move(indices)));
	};
	REQUIRE(answer({0}) == Status::WAITING);
	REQUIRE(std::holds_alternative<Request::CardSelectionDecision>(duel.pending()->payload));
	REQUIRE(answer({0}) == Status::WAITING);
	REQUIRE(std::holds_alternative<Request::SynchroMaterialDecision>(duel.pending()->payload));
	REQUIRE(answer({0, 2, 1}) == Status::WAITING);
	REQUIRE(std::holds_alternative<Request::MonsterLocationDecision>(duel.pending()->payload));
	REQUIRE(answer({0}) == Status::WAITING);
	REQUIRE(std::holds_alternative<Request::MonsterPositionDecision>(duel.pending()->payload));
	auto status = answer({0});
	if (!linked)
	{
		REQUIRE(status == Status::WAITING);
		CHECK(std::get<Request::ChainResponseDecision>(duel.pending()->payload).candidates.front().source == other[0]);
		status = checked_status(duel.reply(second, duel.pending()->id, negate ? Indices{0} : Indices{}));
		if (!negate)
		{
			REQUIRE(status == Status::WAITING);
			const auto trigger = std::get<Request::TriggerOrderDecision>(duel.pending()->payload);
			CHECK(trigger.optional);
			CHECK(trigger.candidates.front().source == own.back());
			status = answer({0});
		}
	}
	REQUIRE(status == Status::IDLE);
	const auto after = duel.snapshot().value();
	CHECK(after.state.player_boards[0].life_points == (linked || negate ? 8100 : 9100));
	CHECK(after.state.player_boards[1].deck_zones.size() + (linked ? 1 : 0) == setup.state.player_boards[1].deck_zones.size());
	CHECK(after.state.cards.at(own.back()).permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == !negate);
	CHECK(flow::MatchReplay::run(128, cards, record).value()->hash() == duel.hash());
}

TEST_CASE("flow::Formula 自己主要阶段不响应自己的强欲之瓶")
{
	constexpr domain::CardCode bottle{83968380};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, bottle}).value();
	flow::DuelSession duel{131, cards, configuration()};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	auto& instances = setup.state.cards;
	instances.at(own[0]).code = formula;
	instances.at(own[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	instances.at(own[1]).code = skull;
	instances.at(own[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	instances.at(own[2]).code = bottle;
	instances.at(own[2]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(setup));
	CHECK(checked_status(duel.start(flow::ActivateAction{own[2], {bottle, 0}})) == Status::IDLE);
	CHECK(duel.snapshot()->state.player_boards[0].deck_zones.size() + 1 == setup.state.player_boards[0].deck_zones.size());
}

TEST_CASE("flow::Formula 发动条件与月之书连锁后重查")
{
	constexpr domain::CardCode moon{14087893};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{star, formula, skull, white, moon}).value();
	auto config = configuration();
	config.first = second;
	flow::MatchRecord record;
	flow::DuelSession duel{129, cards, config, record};
	REQUIRE(checked_status(duel.initialize()) == Status::IDLE);
	auto setup = duel.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto spell = hand_then_extra(setup, second).front();
	auto& instances = setup.state.cards;
	instances.at(own[0]).code = formula;
	instances.at(own[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	instances.at(own[1]).code = skull;
	instances.at(own[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	bool allowed = true, spare = false, twin = false;
	auto victim = own[0];
	SUBCASE("发动时无解")
	{
		allowed = false;
		instances.at(own[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	}
	SUBCASE("战斗阶段")
	{
		allowed = false;
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
	}
	SUBCASE("来源被盖") {}
	SUBCASE("同名卡不能顶替")
	{
		twin = true;
	}
	SUBCASE("唯一非调整被盖")
	{
		victim = own[1];
	}
	SUBCASE("可更换其他非调整")
	{
		victim = own[1];
		spare = true;
	}
	const flow::AdvancePhaseAction end{setup.phase == domain::Phase::BATTLE ? domain::Phase::MAIN_2 : domain::Phase::END};
	if (!allowed)
	{
		REQUIRE(duel.restore(setup));
		REQUIRE(checked_status(duel.start(end)) == Status::IDLE);
		return;
	}
	if (twin || spare)
	{
		instances.at(own[2]).code = twin ? formula : skull;
		instances.at(own[2]).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
	}
	instances.at(spell).code = moon;
	instances.at(spell).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	REQUIRE(duel.restore(setup));
	REQUIRE(checked_status(duel.start(end)) == Status::WAITING);
	const auto choose = [&]()
	{
		return checked_status(duel.reply(first, duel.pending()->id, {0}));
	};
	REQUIRE(choose() == Status::WAITING);
	REQUIRE(checked_status(duel.reply(second, duel.pending()->id, {0})) == Status::WAITING);
	const auto options = std::get<Request::CardSelectionDecision>(duel.pending()->payload);
	const auto it = std::ranges::find(options.candidates, victim);
	REQUIRE(it != options.candidates.end());
	auto status = checked_status(duel.reply(second, duel.pending()->id, {static_cast<std::size_t>(it - options.candidates.begin())}));
	if (twin)
	{
		// 另一个实例可独立连锁,但不能代替原来源
		while (status == Status::WAITING)
		{
			const auto response = std::get<Request::ChainResponseDecision>(duel.pending()->payload);
			REQUIRE(response.candidates.size() == 1);
			CHECK(response.candidates.front().source == own[2]);
			status = checked_status(duel.reply(first, duel.pending()->id, {}));
		}
	}
	if (spare)
	{
		REQUIRE(status == Status::WAITING);
		REQUIRE(choose() == Status::WAITING);
		const auto selection = std::get<Request::SynchroMaterialDecision>(duel.pending()->payload).selection;
		REQUIRE(selection.requirement.candidates.size() == 2);
		CHECK(domain::column_of(selection.requirement.candidates.back().location) == Column::C3);
		REQUIRE(checked_status(duel.reply(first, duel.pending()->id, {0, 1})) == Status::WAITING);
		REQUIRE(choose() == Status::WAITING);
		status = choose();
	}
	REQUIRE(status == Status::IDLE);
	const auto after = duel.snapshot().value();
	CHECK(domain::position_of(after.state.cards.at(victim).placement) == Position::FACE_DOWN_DEFENSE);
	CHECK(domain::zone_of(after.state.cards.at(own[0]).placement) == (spare ? Zone::GRAVEYARD : Zone::MONSTER));
	CHECK(flow::MatchReplay::run(130, cards, record).value()->hash() == duel.hash());
}
