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
	using Slot = domain::AnyMonsterLocation;
	using Arrows = execution::LinkField::markers_type;
	using enum domain::LinkMarker;
	constexpr domain::CardCode decode{1861629}, talker{53413628}, honey{34472920}, guard{2220237}, ufo{7602840}, blue{89631139};
	constexpr domain::CardCode ip{65741786};
	constexpr domain::CardCode nova{58069384}, cyber{70095154}, judgment{41420027}, reborn{83764718}, torrential{53582587}, mandatory{70500078}, negate{70500080};

	// 原版返回的操作席相对位,共享格换算为项目的物理列
	[[nodiscard]] auto slot(const domain::Player side, const std::size_t index) -> Slot
	{
		if (index < 5)
		{
			return domain::MonsterLocation{domain::field_columns[index]};
		}
		return domain::ExtraMonsterLocation{domain::extra_columns[side == first ? index - 5 : 6 - index]};
	}

	[[nodiscard]] auto mask_of(const domain::Player side, const execution::LinkField::locations_type& locations) -> unsigned
	{
		unsigned result = 0;
		for (auto i = 0uz; i < 7; ++i)
		{
			if (std::ranges::contains(locations, slot(side, i)))
			{
				result |= 1u << i;
			}
		}
		return result;
	}

	[[nodiscard]] auto configuration() -> flow::DuelConfig
	{
		flow::DuelConfig config{};
		for (auto& deck: config.decks)
		{
			deck.assign(12, ufo);
		}
		config.hand_size = 6;
		config.extra_decks[0] = {decode, decode};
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

TEST_CASE("execution::Link 精确合计、重复格和非法列")
{
	const auto a = slot(first, 0), b = slot(first, 1), c = slot(first, 2);
	execution::LinkField field{first};
	field.add(a, first, {TOP, BOTTOM});
	field.add(b, first, {LEFT, RIGHT});
	field.add(c, first, {TOP, BOTTOM_LEFT, BOTTOM_RIGHT});
	const execution::LinkRequirement rule{{TOP, BOTTOM_LEFT, BOTTOM_RIGHT}, 2, 3, {a, b, c}};
	CHECK(rule.accepts(field, std::array{a, b}));
	CHECK(rule.accepts(field, std::array{a, b, c}));
	CHECK_FALSE(rule.accepts(field, std::array{a, a}));
	CHECK_FALSE(rule.accepts(field, std::array{c}));
	CHECK_FALSE(rule.accepts(field, std::array{c, slot(first, 4)}));
	CHECK(field.material_value(domain::ExtraMonsterLocation{Column::C1}) == 0);
	CHECK(field.material_value(domain::MonsterLocation{static_cast<Column>(255)}) == 0);
	field.add(a, first, {});
	CHECK_FALSE(rule.accepts(field, std::array{a, c}));
	field.add(b, second, {TOP});
	CHECK(rule.accepts(field, std::array{a, b}));
	const auto shared = slot(first, 5);
	field.add(shared, second, {TOP, BOTTOM});
	CHECK(field.material_value(shared) == 0);
	CHECK(field.destinations(std::array{shared}, rule.target).empty());
}

TEST_CASE("execution::LinkSelection 锁定发动来源并只允许可完成的素材组")
{
	using Indices = execution::LinkSelection::indices_type;
	const auto source = domain::MonsterLocation{Column::C1};
	const auto other = domain::MonsterLocation{Column::C2};
	execution::LinkField field{first};
	field.add(source, first, {TOP, BOTTOM_LEFT});
	field.add(other, first, {TOP});
	execution::LinkSelection selection
	{
			.requirement = {.target = {TOP, BOTTOM_LEFT}, .min_materials = 2, .max_materials = 2, .candidates = {source, other}},
			.field = field,
			.required = 0
	};
	CHECK(selection.can_finish({}));
	CHECK(selection.can_finish(Indices{0}));
	CHECK(selection.accepts(Indices{0, 1}));
	CHECK_FALSE(selection.accepts(Indices{1, 0, 1}));
	CHECK_FALSE(selection.accepts(Indices{1}));
	CHECK(selection.can_finish(Indices{1})); // 选材尚未完成,缺少的必选来源仍可补入
}

TEST_CASE("flow::Link 百变莱娜在原链中的召唤时点、必选素材与重放")
{
	using Indices = flow::DuelSession::indices_type;
	constexpr domain::CardCode draw{70500002};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{ip, decode, ufo, draw, judgment}).value();
	auto config = configuration();
	config.first = second;
	flow::MatchRecord record;
	flow::DuelSession session{81, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto other = hand_then_extra(setup, second);
	auto& board = setup.state.cards;
	board.at(own[0]).code = ip;
	board.at(own[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	board.at(own[1]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	board.at(own[2]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	board.at(own[3]).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
	board.at(other[0]).code = judgment;
	board.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	bool chain_two = false, negate_summon = false;
	SUBCASE("主要阶段1连锁1放过神宣") {}
	SUBCASE("主要阶段2连锁1神宣无效召唤")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::MAIN_2;
		negate_summon = true;
	}
	SUBCASE("连锁2先连接再抽卡,不插入神宣")
	{
		chain_two = true;
		board.at(other[1]).code = draw;
		board.at(other[1]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	}
	REQUIRE(session.restore(setup));
	const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
	flow::PlayerSession actor{session, first}, opponent{session, second};
	const flow::DuelAction start = chain_two ? flow::DuelAction{flow::ActivateAction{other[1], {draw, 0}}} : flow::DuelAction{flow::AdvancePhaseAction{domain::Phase::END}};
	REQUIRE(checked_status(session.start(start)) == Status::WAITING);
	const auto response = std::get<Request::ChainResponseDecision>(session.pending()->payload);
	REQUIRE(response.candidates.size() == 1);
	CHECK(response.candidates.front().source == own[0]);
	CHECK(response.length == (chain_two ? 1 : 0));
	REQUIRE(checked_status(actor.reply(session.pending()->id, {0})) == Status::WAITING);
	const auto extra = std::get<Request::CardSelectionDecision>(session.pending()->payload);
	REQUIRE(extra.candidates.size() == 2);
	REQUIRE_FALSE(opponent.pending().value());
	REQUIRE(checked_status(actor.reply(session.pending()->id, {1})) == Status::WAITING);
	const auto chosen_step = record.steps.size() - 1;
	const auto pending = session.pending().value();
	const auto& question = std::get<Request::LinkMaterialDecision>(pending.payload);
	CHECK(question.card == extra.candidates[1]);
	const auto& selection = question.selection;
	const auto& candidates = selection.requirement.candidates;
	REQUIRE(candidates.size() == 4);
	const auto required = selection.required;
	REQUIRE(candidates.at(required) == slot(first, 5));
	const auto index = [&](const std::size_t i)
	{
		return static_cast<std::size_t>(std::ranges::find(candidates, slot(first, i)) - candidates.begin());
	};
	const auto a = index(0), b = index(1), c = index(2);
	const auto before = session.hash();
	for (const auto& invalid: std::array{Indices{}, Indices{required}, Indices{a, b, c}, Indices{required, a, a}, Indices{required, 99}})
	{
		CHECK_FALSE(actor.reply(pending.id, invalid));
		CHECK(session.pending()->id == pending.id);
		CHECK(session.hash() == before);
		CHECK(record.steps.size() == chosen_step + 1);
	}
	CHECK_FALSE(opponent.reply(pending.id, {required, a}));
	REQUIRE(checked_status(actor.reply(pending.id, {required, a})) == Status::WAITING);
	CHECK_FALSE(actor.reply(pending.id, {required, a}));
	const auto slots = std::get<Request::MonsterLocationDecision>(session.pending()->payload);
	CHECK(mask_of(first, slots.candidates) == 0x60);
	CHECK(std::get<flow::MatchRecord::Reply>(record.steps.back().input).decision == execution::Decision::Kind::LINK_MATERIAL);
	auto status = checked_status(actor.reply(session.pending()->id, {1}));
	if (!chain_two)
	{
		REQUIRE(status == Status::WAITING);
		REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == other[0]);
		status = checked_status(opponent.reply(session.pending()->id, negate_summon ? Indices{0} : Indices{}));
	}
	REQUIRE(status == Status::IDLE);
	const auto result = session.snapshot().value();
	const auto& summoned = result.state.cards.at(question.card);
	CHECK(result.state.player_boards[1].deck_zones.size() + chain_two == setup.state.player_boards[1].deck_zones.size());
	CHECK(domain::zone_of(summoned.placement) == (negate_summon ? Zone::GRAVEYARD : Zone::EXTRA_MONSTER));
	CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == !negate_summon);
	if (!negate_summon)
	{
		CHECK(domain::position_of(summoned.placement) == Position::FACE_UP_ATTACK);
		CHECK(summoned.summon_record.method == domain::SummonMethod::LINK);
		CHECK(summoned.summon_record.materials == flow::handles_type{own[1], own[0]});
	}
	for (const auto handle: {own[0], own[1]})
	{
		CHECK(domain::zone_of(result.state.cards.at(handle).placement) == Zone::GRAVEYARD);
		CHECK(result.state.cards.at(handle).move_provenance.reason == utility::EnumMask{domain::Reason::LINK});
	}
	CHECK(flow::MatchReplay::run(82, cards, record).value()->hash() == session.hash());
	CHECK(flow::MatchReplay::run(83, cards, record, &checkpoint).value()->hash() == session.hash());
	std::get<flow::MatchRecord::Reply>(record.steps[chosen_step].input).indices = {0};
	const auto replay = flow::MatchReplay::run(84, cards, record);
	REQUIRE_FALSE(replay);
	CHECK(replay.error().step == chosen_step);
	CHECK(replay.error().reason == flow::MatchReplay::Mismatch::ORDER);
}

TEST_CASE("flow::Link 百变莱娜的发动条件和结算时的来源关联")
{
	constexpr domain::CardCode wing{63356631};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{ip, decode, ufo, wing, blue}).value();
	auto config = configuration();
	config.first = second;
	flow::DuelSession session{85, cards, config};
	REQUIRE(session.initialize());
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto trap = hand_then_extra(setup, second).front();
	auto& board = setup.state.cards;
	board.at(own[0]).code = ip;
	board.at(own[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	board.at(own[1]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
	bool interrupt = false;
	SUBCASE("没有合格的另一只素材")
	{
		board.at(own[1]).code = blue;
	}
	SUBCASE("额外怪兽不能使用连接怪兽作为素材")
	{
		board.at(own[6]).code = ip;
		board.at(own[7]).code = ip;
	}
	SUBCASE("本方主要阶段")
	{
		setup.turn_player = first;
	}
	SUBCASE("对方战斗阶段")
	{
		setup.turn_id = domain::TurnId{3};
		setup.phase = domain::Phase::BATTLE;
	}
	SUBCASE("凤翼的爆风使来源离场,同名卡不能代替或再次使用")
	{
		interrupt = true;
		board.at(own[2]).code = ip;
		board.at(own[2]).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK};
		board.at(trap).code = wing;
		board.at(trap).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	}
	REQUIRE(session.restore(setup));
	const flow::AdvancePhaseAction end{setup.phase == domain::Phase::BATTLE ? domain::Phase::MAIN_2 : domain::Phase::END};
	if (!interrupt)
	{
		REQUIRE(checked_status(session.start(end)) == Status::IDLE);
		return;
	}
	REQUIRE(checked_status(session.start(end)) == Status::WAITING);
	const auto options = std::get<Request::ChainResponseDecision>(session.pending()->payload);
	REQUIRE(options.candidates.size() == 2);
	REQUIRE(options.candidates[0].source == own[0]);
	REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::WAITING);
	REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::WAITING);
	REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::WAITING);
	const auto targets = std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates;
	const auto found = std::ranges::find(targets, own[0]);
	REQUIRE(found != targets.end());
	REQUIRE(checked_status(session.reply(second, session.pending()->id, {static_cast<std::size_t>(found - targets.begin())})) == Status::IDLE);
	const auto result = session.snapshot().value();
	CHECK(domain::zone_of(result.state.cards.at(own[0]).placement) == Zone::EXTRA_DECK);
	CHECK(result.state.player_boards[0].deck_zones == setup.state.player_boards[0].deck_zones);
	CHECK(domain::zone_of(result.state.cards.at(own[1]).placement) == Zone::MONSTER);
	CHECK(domain::zone_of(result.state.cards.at(own[2]).placement) == Zone::MONSTER);
	CHECK(checked_status(session.start(end)) == Status::IDLE);
}

TEST_CASE("execution::Link 逐张枚举贡献分配,交叉检查所有目标连接值")
{
	using enum domain::LinkMarker;
	const std::array directions{TOP, TOP_RIGHT, RIGHT, BOTTOM_RIGHT, BOTTOM, BOTTOM_LEFT, LEFT, TOP_LEFT};
	execution::LinkField field{first};
	execution::LinkRequirement rule{{}, 1, 1, {}};
	const std::array values{1u, 2u, 2u, 3u, 4u, 5u, 6u};
	Arrows arrows{};
	for (auto i = 0uz; i < values.size(); ++i)
	{
		const auto location = slot(first, i);
		rule.candidates.push_back(location);
		while (arrows.size() < values[i])
		{
			arrows.add_with(directions[arrows.size()]);
		}
		field.add(location, first, arrows);
	}
	for (unsigned mask = 1; mask < 128; ++mask)
	{
		execution::LinkField::locations_type group{};
		for (auto i = 0uz; i < values.size(); ++i)
		{
			if (mask & (1u << i))
			{
				group.push_back(rule.candidates[i]);
			}
		}
		std::array<bool, 9> totals{};
		for (unsigned choice = 0; choice < 128; ++choice)
		{
			unsigned total = 0;
			for (auto i = 0uz; i < values.size(); ++i)
			{
				if (mask & (1u << i))
				{
					total += (choice & (1u << i)) ? values[i] : 1;
				}
			}
			if (total < totals.size())
			{
				totals[total] = true;
			}
		}
		rule.target = {};
		for (const auto arrow: directions)
		{
			rule.target.add_with(arrow);
			rule.max_materials = static_cast<execution::LinkRequirement::size_type>(rule.target.size());
			CHECK(rule.accepts(field, group) == totals[rule.target.size()]);
		}
	}
}

TEST_CASE("execution::Link 共享格镜像、试放互指及跨对方路径")
{
	const Arrows target{TOP, BOTTOM_LEFT, BOTTOM_RIGHT};
	for (const auto side: {first, second})
	{
		const auto other = domain::opponent_of(side);
		const auto left = slot(side, 5);
		const auto m1 = slot(side, 0), m2 = slot(side, 1), m3 = slot(side, 2), m4 = slot(side, 3), m5 = slot(side, 4);
		const auto check = [&](const execution::LinkField& field, const execution::LinkField::locations_type& removed, const unsigned expected)
		{
			CHECK(mask_of(side, field.destinations(removed, target)) == expected);
		};

		execution::LinkField opponent{side};
		opponent.add(slot(other, 5), other, target);
		check(opponent, {}, 0x28);
		opponent.add(slot(other, 6), other, target);
		check(opponent, {}, 0x0a);
		execution::LinkField mirrored{side};
		mirrored.add(slot(other, 6), other, target);
		check(mirrored, {}, 0x42);

		execution::LinkField both{side};
		both.add(left, side, target);
		both.add(slot(other, 5), other, target);
		both.add(m1, side, {LEFT, RIGHT});
		both.add(m3, side, {});
		check(both, {m1, m3}, 0x0d);
		both.add(left, side, {LEFT, RIGHT});
		check(both, {m1, m3}, 0x08);

		execution::LinkField control{side};
		control.add(m1, side, {});
		control.add(m2, side, {});
		control.add(m3, side, {});
		control.add(m4, side, {TOP, RIGHT});
		check(control, {m1, m2, m3}, 0x70);
		check(control, {m2, m4}, 0x60);

		execution::LinkField extra{side};
		extra.add(left, side, {BOTTOM});
		extra.add(m2, side, {TOP, RIGHT});
		extra.add(m3, side, {TOP_RIGHT, RIGHT, BOTTOM_LEFT, LEFT});
		extra.add(m4, side, {});
		extra.add(m5, side, {LEFT, RIGHT});
		check(extra, {m4, m5}, 0x48);
		auto completed = extra;
		completed.add(slot(side, 6), side, target);
		check(completed, {m4, m5, slot(side, 6)}, 0x48);
		check(completed, {m2, m4, slot(side, 6)}, 0x0a);
		check(extra, {m2, m4}, 0x0a);
		extra.add(m2, side, {LEFT, RIGHT});
		check(extra, {m4, m5}, 0x09);

		execution::LinkField cross{side};
		cross.add(left, side, target);
		cross.add(m1, side, {LEFT, RIGHT});
		cross.add(m3, side, {});
		for (const auto& position: {m2, m4})
		{
			cross.add(position, other, {TOP, RIGHT, BOTTOM, LEFT});
		}
		cross.add(m3, other, {LEFT, RIGHT});
		check(cross, {m1, m3}, 0x45);
		cross.add(m3, other, {BOTTOM});
		check(cross, {m1, m3}, 0x05);
	}
}

TEST_CASE("client::Link 两席穷举每组请求、点击顺序与撤回,对照原版落点")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, talker, honey, ufo}).value();
	using Special = flow::action::SpecialSummon;
	for (const auto side: {first, second})
	{
		for (const auto web: {false, true})
		{
			auto config = configuration();
			config.first = side;
			config.extra_decks[1] = {decode, decode};
			service::MatchDriver driver{50, cards, config};
			REQUIRE(driver.initialize());
			auto setup = driver.snapshot().value();
			setup.phase = domain::Phase::MAIN_1;
			const auto own = hand_then_extra(setup, side);
			const auto places = web ? std::vector{5uz, 2uz, 3uz, 4uz} : std::vector{5uz, 0uz, 2uz};
			// 位0是左共享格,其余位从左到右。不用被测算法生成预期。
			const std::array<unsigned, 16> masks = web
				                                       ? std::array<unsigned, 16>{0, 0, 0, 0x60, 0, 0x60, 0, 0x60, 0, 0x60, 0, 0x60, 0, 0x60, 2, 0}
				                                       : std::array<unsigned, 16>{0, 0, 0, 0x60, 0, 0, 5, 0x60};
			flow::CardLocations locations;
			for (auto i = 0uz; i < places.size(); ++i)
			{
				auto& card = setup.state.cards.at(own[i]);
				const auto place = slot(side, places[i]);
				card.placement = std::visit(
					[](const auto& location) -> domain::Placement
					{
						return domain::make_placement(location, Position::FACE_UP_ATTACK);
					},
					place
				);
				card.code = i == 0 ? (web ? talker : decode) : (!web && i == 1 ? honey : ufo);
				locations.push_back(flow::CardLocation::monster(side, place));
			}
			const flow::CardLocation target{side, Zone::EXTRA_DECK, {}, 1};
			const auto update = driver.restore(setup).value();
			const auto& active = side == first ? update.first : update.second;
			CHECK_FALSE((side == first ? update.second : update.first).actions);
			client::Session actor{50, side};
			REQUIRE(actor.apply(active));
			REQUIRE(actor.begin_special_summon(target));
			const auto limit = 1u << places.size();
			const auto verify = [&](const unsigned selected)
			{
				const auto& draft = *actor.special_summon_draft();
				CHECK(mask_of(side, draft.destinations) == masks[selected]);
				unsigned next = 0;
				for (auto group = selected; group < limit; ++group)
				{
					if (masks[group] && (group & selected) == selected)
					{
						next |= group & ~selected;
					}
				}
				for (auto i = 0uz; i < locations.size(); ++i)
				{
					CHECK(std::ranges::contains(draft.candidates, locations[i]) == ((next & (1u << i)) != 0));
				}
			};
			const auto visit = [&](const auto& recurse, const unsigned selected) -> void
			{
				verify(selected);
				for (auto i = 0uz; i < locations.size(); ++i)
				{
					const auto bit = 1u << i;
					if (selected & bit)
					{
						REQUIRE(actor.toggle_input(locations[i]));
						verify(selected ^ bit);
						REQUIRE(actor.toggle_input(locations[i]));
					}
					else if (actor.toggle_input(locations[i]))
					{
						recurse(recurse, selected | bit);
						REQUIRE(actor.toggle_input(locations[i]));
					}
				}
			};
			visit(visit, 0);
			int solutions = 0;
			for (unsigned group = 1; group < limit; ++group)
			{
				Special::link_materials_type selected{};
				for (auto i = 0uz; i < locations.size(); ++i)
				{
					if (group & (1u << i))
					{
						selected.cards.push_back(locations[i]);
					}
				}
				for (auto i = 0uz; i < 7; ++i)
				{
					for (const auto pos: {Position::FACE_UP_ATTACK, Position::FACE_UP_DEFENSE})
					{
						CAPTURE(group);
						CAPTURE(i);
						const auto reset = driver.restore(setup).value();
						const auto id = (side == first ? reset.first : reset.second).actions->id;
						const Special action{target, dsl::SummonProcedureRef{decode, 0}, selected, domain::RelativePlayer::SELF, domain::make_placement(slot(side, i), pos)};
						const auto result = driver.start(side, id, action);
						const auto expected = pos == Position::FACE_UP_ATTACK && (masks[group] & (1u << i));
						REQUIRE(result.has_value() == expected);
						if (result)
						{
							++solutions;
							const auto state = driver.snapshot().value();
							CHECK(state.state.cards.at(own[7]).summon_record.method == domain::SummonMethod::LINK);
							CHECK(domain::zone_of(state.state.cards.at(own[6]).placement) == Zone::EXTRA_DECK);
						}
					}
				}
			}
			CHECK(solutions == (web ? 13 : 6));
		}
	}
}

TEST_CASE("flow::Link 提交、无效、苏生与恢复")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, talker, honey, guard, ufo, blue, nova, cyber, judgment, reborn, torrential, mandatory, negate}).value();
	auto config = configuration();
	config.extra_decks[0].push_back(nova);
	flow::MatchRecord record;
	flow::DuelSession session{61, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	const auto other = hand_then_extra(setup, second);
	auto& instances = setup.state.cards;
	for (auto i = 0uz; i < 4; ++i)
	{
		instances.at(own[i]).placement = domain::MonsterPlacement{domain::field_columns[i], Position::FACE_UP_ATTACK};
	}
	instances.at(own[0]).code = talker;
	instances.at(own[0]).owner = second;
	instances.at(own[2]).code = guard;
	instances.at(own[3]).code = blue;
	instances.at(own[4]).code = reborn;
	const auto target = own[7];
	const auto placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	const Action action{target, dsl::SummonProcedureRef{decode, 0}, Action::link_materials_type{{own[1], own[0]}}, domain::RelativePlayer::SELF, placement};
	REQUIRE(session.restore(setup));

	SUBCASE("静态禁用、通常怪兽、错路线与重复输入都不改局面")
	{
		const auto before = session.hash();
		const auto steps = record.steps.size();
		auto bad = action;
		for (const auto& group: std::vector<flow::handles_type>{
				     {}, {own[0]}, {own[0], own[0]}, {own[0], own[2]}, {own[0], own[3]}, {own[0], other[0]},
				     {own[0], own[5]}, {own[0], own[1], own[2]}, {own[0], own[1], own[3]}, {own[0], target}})
		{
			bad.parameters = Action::link_materials_type{group};
			CHECK_FALSE(session.start(bad));
		}
		bad.parameters = Action::xyz_materials_type{{own[1], own[0]}};
		CHECK_FALSE(session.start(bad));
		bad = action;
		bad.route = dsl::SummonProcedureRef{decode, 1};
		CHECK_FALSE(session.start(bad));
		bad = action;
		bad.placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_DEFENSE};
		CHECK_FALSE(session.start(bad));
		bad.placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		CHECK_FALSE(session.start(bad));
		CHECK(session.hash() == before);
		CHECK(record.steps.size() == steps);
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		const auto& saved = std::get<Action>(std::get<flow::DuelAction>(record.steps.back().input));
		CHECK(std::get<Action::link_materials_type>(saved.parameters).cards == flow::handles_type{own[0], own[1]});
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		const auto& result = checkpoint.snapshot.state.cards;
		CHECK(result.at(own[0]).controller == second);
		CHECK(result.at(own[0]).move_provenance.reason.contains(domain::Reason::LINK));
		CHECK(result.at(target).summon_record.method == domain::SummonMethod::LINK);
		CHECK(result.at(target).summon_record.materials == flow::handles_type{own[0], own[1]});
		CHECK(result.at(target).permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		auto later = checkpoint.snapshot;
		auto& monster = later.state.cards.at(target);
		monster.turn_flags = {};
		REQUIRE(session.restore(later));
		const auto hash = session.hash();
		CHECK_FALSE(session.start(flow::ChangePositionAction{target, Position::FACE_UP_DEFENSE}));
		for (const auto position: {Position::FACE_UP_DEFENSE, Position::FACE_DOWN_DEFENSE})
		{
			monster.placement = domain::ExtraMonsterPlacement{Column::EX1, position};
			CHECK_FALSE(session.restore(later));
			CHECK(session.hash() == hash);
		}
		CHECK(flow::MatchReplay::run(62, cards, record, &checkpoint).value()->hash() == hash);
		auto tampered = checkpoint;
		tampered.snapshot.state.cards.at(target).summon_record.materials[0] = own[1];
		CHECK_FALSE(flow::MatchReplay::run(63, cards, record, &tampered));
	}
	SUBCASE("仅无效时按规则送墓,直接素材仍有连接原因")
	{
		instances.at(other[0]).code = negate;
		instances.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		instances.at(own[1]).code = mandatory;
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto after = session.snapshot().value();
		const auto& card = after.state.cards.at(target);
		CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
		CHECK_FALSE(card.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED));
		CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
		CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::DESTROY));
		CHECK(after.state.cards.at(own[1]).move_provenance.reason.contains(domain::Reason::LINK));
		CHECK(after.state.player_boards[0].life_points == config.life_points + 100);
	}
	SUBCASE("共享格表攻连接参与战斗,使用攻击力计算伤害")
	{
		REQUIRE(checked_status(session.start(action)) == Status::IDLE);
		auto battle = session.snapshot().value();
		battle.phase = domain::Phase::BATTLE;
		battle.turn_player = second;
		battle.state.cards.at(other[0]).code = blue;
		battle.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(battle));
		CHECK_FALSE(session.start(flow::DeclareAttackAction{other[0], std::nullopt}));
		REQUIRE(checked_status(session.start(flow::DeclareAttackAction{other[0], target})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(domain::zone_of(result.state.cards.at(target).placement) == Zone::GRAVEYARD);
		CHECK(result.state.player_boards[0].life_points == config.life_points - 700);
	}
	SUBCASE("激流葬破坏后可以苏生,神宣无效后不可以")
	{
		auto trap = judgment;
		SUBCASE("神之宣告") {}
		SUBCASE("激流葬")
		{
			trap = torrential;
		}
		instances.at(other[0]).code = trap;
		instances.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(action)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto after = session.snapshot().value();
		const auto& card = after.state.cards.at(target);
		CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
		CHECK(card.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == (trap == torrential));
		CHECK(card.move_provenance.reason.contains(domain::Reason::DESTROY));
		CHECK(after.state.cards.at(own[1]).move_provenance.reason.contains(domain::Reason::LINK));
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[4], {reborn, 0}})) == Status::WAITING);
		REQUIRE(checked_status(test::place_hand_spell(session)) == Status::WAITING);
		const auto choices = std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates;
		const auto found = std::ranges::find(choices, target);
		CHECK((found != choices.end()) == (trap == torrential));
		const auto index = found == choices.end() ? 0uz : static_cast<std::size_t>(found - choices.begin());
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {index})) == Status::WAITING);
		const auto status = checked_status(session.reply(first, session.pending()->id, {0}));
		if (trap == torrential)
		{
			CHECK(status == Status::IDLE);
			CHECK(domain::is_face_up_attack(session.snapshot()->state.cards.at(target).placement));
		}
		else if (status == Status::WAITING)
		{
			REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::IDLE);
		}
	}
	SUBCASE("带两张素材的新星只计一只,附属卡按持有者规则清算并必发一次")
	{
		instances.at(own[1]).code = cyber;
		instances.at(own[2]).code = cyber;
		instances.at(own[2]).owner = second;
		REQUIRE(session.restore(setup));
		const Action xyz{own[8], dsl::SummonProcedureRef{nova, 0}, Action::xyz_materials_type{{own[1], own[2]}},
		                 domain::RelativePlayer::SELF, domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK}};
		REQUIRE(checked_status(session.start(xyz)) == Status::IDLE);
		auto before = session.snapshot().value();
		before.state.cards.at(own[2]).code = mandatory;
		REQUIRE(session.restore(before));
		auto use = action;
		use.parameters = Action::link_materials_type{{own[8], own[0]}};
		REQUIRE(checked_status(session.start(use)) == Status::IDLE);
		const auto after = session.snapshot().value();
		const auto& result = after.state.cards;
		CHECK(result.at(target).summon_record.materials == flow::handles_type{own[0], own[8]});
		CHECK(result.at(own[8]).move_provenance.reason.contains(domain::Reason::LINK));
		CHECK(result.at(own[8]).overlays.empty());
		CHECK(after.state.player_boards[1].life_points == config.life_points + 100);
		for (const auto handle: {own[1], own[2]})
		{
			const auto& card = result.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.controller == card.owner);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::LINK));
			CHECK(std::ranges::count(after.state.player_boards[std::to_underlying(card.owner)].selection_order, handle) == 1);
		}
	}
	CHECK(flow::MatchReplay::run(64, cards, record).value()->hash() == session.hash());
}

TEST_CASE("client::Link 数值可达但无落点时必须继续,撤回后重算")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, honey, ufo}).value();
	service::MatchDriver driver{70, cards, configuration()};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto own = hand_then_extra(setup, first);
	auto& instances = setup.state.cards;
	instances.at(own[0]).code = honey;
	instances.at(own[0]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(own[1]).code = honey;
	instances.at(own[1]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	instances.at(own[2]).placement = domain::MonsterPlacement{Column::C3, Position::FACE_UP_DEFENSE};
	const auto update = driver.restore(setup).value();
	client::Session actor{70, first};
	REQUIRE(actor.apply(update.first));
	REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 0}));
	const flow::CardLocation left{{}, Zone::EXTRA_MONSTER, Column::EX1, {}};
	REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C1, {}}));
	REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C3, {}}));
	CHECK(actor.special_summon_draft()->destinations.empty());
	CHECK(actor.special_summon_draft()->candidates == flow::CardLocations{left});
	CHECK_FALSE(actor.confirm());
	REQUIRE(actor.toggle_input(left));
	CHECK(mask_of(first, actor.special_summon_draft()->destinations) == 0x60);
	REQUIRE(actor.select_destination(slot(first, 5)));
	REQUIRE(actor.undo());
	CHECK_FALSE(actor.special_summon_draft()->destination);
	REQUIRE(actor.toggle_input(left));
	CHECK(actor.special_summon_draft()->destinations.empty());
}
