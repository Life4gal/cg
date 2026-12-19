#include "fixture.hpp"
#include "session_checks.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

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
	flow::PlayerSession defender_view{session, defender};
	flow::PlayerSession attacker_view{session, attacker};
	CHECK_FALSE(session.start(attack).has_value());
	REQUIRE(session.restore(setup).has_value());
	const auto initial = session.hash();
	CHECK_FALSE(session.start({source, flow::Handle{}}).has_value());
	CHECK_FALSE(session.start({source, observer}).has_value());
	CHECK(session.hash() == initial);

	SUBCASE("宣言直击后放过连锁,动作结束后继续下一次攻击")
	{
		REQUIRE(checked_status(session.start({source, std::nullopt})) == Status::WAITING);
		const auto request = session.pending().value();
		REQUIRE(checked_status(session.reply(defender, request.id, {})) == Status::IDLE);
		CHECK_FALSE(session.pending().has_value());
		REQUIRE(checked_status(session.start({observer, removed})) == Status::WAITING);
		CHECK(session.pending()->id.sequence > request.id.sequence);
		CHECK_FALSE(session.reply(defender, request.id, {0}).has_value());
	}

	SUBCASE("攻击直接决胜")
	{
		setup.state.player_boards[0].life_points = 500;
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start({source, std::nullopt})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(defender, session.pending()->id, {})) == Status::FINISHED);
		CHECK(session.snapshot()->outcome.has_value());
		for (auto* participant: {&defender_view, &attacker_view})
		{
			CHECK_FALSE(participant->pending().value().has_value());
			const auto view = participant->view().value();
			REQUIRE(view.outcome.has_value());
			CHECK(view.outcome->winner == attacker);
		}
		CHECK_FALSE(session.start(attack).has_value());
	}

	SUBCASE("两局分别等待,关闭其中一局不影响另一局")
	{
		REQUIRE(checked_status(session.start(attack)) == Status::WAITING);
		const auto chain = session.pending().value();
		{
			flow::DuelSession other_session{2, *cards, config};
			REQUIRE(other_session.restore(setup).has_value());
			REQUIRE(checked_status(other_session.start(attack)) == Status::WAITING);
			CHECK_FALSE(other_session.reply(defender, chain.id, {0}).has_value());
			REQUIRE(checked_status(other_session.reply(defender, other_session.pending()->id, {0})) == Status::WAITING);
			CHECK(std::holds_alternative<Request::CardSelectionDecision>(other_session.pending()->payload));
		}
		CHECK(session.pending()->id == chain.id);
		REQUIRE(checked_status(session.reply(defender, chain.id, {})) == Status::IDLE);
	}

	SUBCASE("两项必发需要完整且无重复的顺序")
	{
		const auto another = put(own.at(2), watcher, domain::MonsterPlacement{domain::FieldColumn::C3, domain::Position::FACE_UP_ATTACK});
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(attack)) == Status::WAITING);
		const auto request = session.pending().value();
		CHECK(request.player == attacker);
		const auto& triggers = std::get<Request::TriggerOrderDecision>(request.payload);
		CHECK_FALSE(triggers.optional);
		REQUIRE(triggers.candidates.size() == 2);
		CHECK(triggers.candidates[0].source == observer);
		CHECK(triggers.candidates[1].source == another);
		const auto prompt = attacker_view.pending().value().value();
		const auto& order = std::get<flow::PlayerDecisionView::TriggerOrderDecision>(prompt.payload);
		CHECK(prompt.id == request.id);
		CHECK_FALSE(order.optional);
		REQUIRE(order.candidates.size() == 2);
		CHECK(order.candidates[0].source.column == domain::FieldColumn::C2);
		CHECK(order.candidates[1].source.column == domain::FieldColumn::C3);
		CHECK(order.candidates[0].event == dsl::TriggerSource{domain::EventCode::ATTACK_DECLARED});
		CHECK_FALSE(defender_view.pending().value().has_value());
		const auto before = session.hash();
		CHECK_FALSE(attacker_view.reply(request.id, {0}).has_value());
		CHECK_FALSE(attacker_view.reply(request.id, {1, 1}).has_value());
		CHECK_FALSE(attacker_view.reply(request.id, {0, 2}).has_value());
		CHECK(session.pending()->id == request.id);
		CHECK(session.hash() == before);

		REQUIRE(checked_status(attacker_view.reply(request.id, {1, 0})) == Status::WAITING);
		const auto chain = session.pending().value();
		CHECK(std::get<Request::ChainResponseDecision>(chain.payload).length == 2);
		REQUIRE(checked_status(session.reply(defender, chain.id, {})) == Status::WAITING);
		const auto damage = session.pending().value();
		CHECK(std::get<Request::TriggerOrderDecision>(damage.payload).candidates.size() == 2);
		const auto step = attacker_view.pending().value().value();
		const auto& next = std::get<flow::PlayerDecisionView::TriggerOrderDecision>(step.payload);
		CHECK(next.candidates.at(0).event == dsl::TriggerSource{dsl::PeriodRef{domain::DamageStep::START}});
		REQUIRE(checked_status(attacker_view.reply(damage.id, {0, 1})) == Status::IDLE);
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
			const auto defending = defender_view.view().value();
			const auto attacking = attacker_view.view().value();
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

		REQUIRE(checked_status(session.start(attack)) == Status::WAITING);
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
			REQUIRE(checked_status(session.reply(defender, chain.id, {0})) == Status::WAITING);
			CHECK_FALSE(session.reply(defender, chain.id, {0}).has_value());
			const auto target = verify_pending(defender, 2, 2);
			CHECK_FALSE(session.reply(defender, target.id, {}).has_value());
			const auto& selection = std::get<Request::CardSelectionDecision>(target.payload);
			CHECK(selection.min == 1);
			CHECK(selection.max == 1);
			CHECK(selection.candidates == std::vector{removed, remaining});
			CHECK(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates == selection.candidates);

			REQUIRE(checked_status(session.reply(defender, target.id, {0})) == Status::WAITING);
			const auto replay = verify_pending(attacker, 3, 3);
			CHECK_FALSE(session.reply(attacker, replay.id, {}).has_value());
			const auto& choices = std::get<Request::AttackReplayDecision>(replay.payload);
			CHECK(choices.attacker == source);
			REQUIRE(choices.candidates.size() == 3);
			CHECK(std::holds_alternative<execution::CancelAttack>(choices.candidates[0]));
			CHECK(std::holds_alternative<execution::DirectAttack>(choices.candidates[1]));
			CHECK(std::get<flow::Handle>(choices.candidates[2]) == remaining);
			const auto visible = attacker_view.pending().value().value();
			const auto& options = std::get<flow::PlayerDecisionView::AttackReplayDecision>(visible.payload);
			CHECK(visible.id == replay.id);
			REQUIRE(options.candidates.size() == 3);
			CHECK(std::holds_alternative<execution::CancelAttack>(options.candidates[0]));
			CHECK(std::holds_alternative<execution::DirectAttack>(options.candidates[1]));
			CHECK(std::get<flow::CardLocation>(options.candidates[2]).column == second.column);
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
				REQUIRE(checked_status(session.reply(attacker, replay.id, {answer})) == Status::IDLE);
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
	flow::PlayerSession participant{session, domain::Player::FIRST};

	const auto uninitialized = participant.view();
	REQUIRE_FALSE(uninitialized.has_value());
	CHECK(uninitialized.error().reason == domain::RejectReason::NOT_INITIALIZED);
	const auto uninitialized_question = participant.pending();
	REQUIRE_FALSE(uninitialized_question.has_value());
	CHECK(uninitialized_question.error().reason == domain::RejectReason::NOT_INITIALIZED);
	CHECK_FALSE(session.catalog().has_value());
	CHECK_FALSE(session.expand(flow::CatalogAction::ADVANCE_PHASE).has_value());
	CHECK_FALSE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).has_value());
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	CHECK_FALSE(participant.pending().value().has_value());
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
	if (checked_status(advance) == Status::WAITING)
	{
		const auto pending = session.pending();
		REQUIRE(pending.has_value());
		CHECK_FALSE(session.catalog().has_value());
		CHECK_FALSE(session.expand(flow::CatalogAction::NORMAL_SUMMON).has_value());
		CHECK_FALSE(session.start(flow::CatalogActionPayload{flow::AdvancePhaseAction{}}).has_value());
		CHECK_FALSE(session.restore(*snapshot).has_value());
		REQUIRE(checked_status(session.reply(pending->player, pending->id, {})) == Status::IDLE);
	}
	CHECK(session.catalog().has_value());
}

TEST_CASE("flow::DuelSession 选发允许放过,一对一仅剩牌组候选时仍按混合区域答复")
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
	flow::PlayerSession participant{session, first};
	flow::PlayerSession opponent{session, domain::Player::SECOND};
	REQUIRE(session.restore(setup).has_value());
	REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {.code = code, .index = 0}}})) == Status::WAITING);
	REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
	if (code == one_for_one)
	{
		const auto cost = participant.pending().value().value();
		REQUIRE(std::holds_alternative<flow::PlayerDecisionView::CardSelectionDecision>(cost.payload));
		REQUIRE(checked_status(participant.reply(cost.id, {0})) == Status::WAITING);
	}
	const auto request = session.pending().value();
	const auto before = session.hash();
	CHECK_FALSE(opponent.pending().value().has_value());
	const auto result = participant.pending();
	if (code == quick_spell)
	{
		const auto& triggers = std::get<flow::DecisionRequest::TriggerOrderDecision>(request.payload);
		REQUIRE(triggers.optional);
		CHECK(triggers.candidates.size() == 2);
		const auto& order = std::get<flow::PlayerDecisionView::TriggerOrderDecision>(result.value().value().payload);
		CHECK(order.optional);
		REQUIRE(order.candidates.size() == 2);
		CHECK(order.candidates[0].effect == dsl::EffectRef{.code = optional, .index = 0});
		CHECK(order.candidates[1].effect == dsl::EffectRef{.code = optional, .index = 1});
		CHECK_FALSE(opponent.reply(request.id, {0}).has_value());
		CHECK(session.hash() == before);
		REQUIRE(checked_status(participant.reply(request.id, {})) == Status::IDLE);
		return;
	}

	using Request = flow::PlayerDecisionView;
	const auto& mixed = std::get<Request::CardSelectionDecision>(result.value().value().payload);
	CHECK(mixed.min == 1);
	CHECK(mixed.max == 1);
	REQUIRE(mixed.candidates.size() == 1);
	CHECK(std::get<Request::DeckCard>(mixed.candidates.front()).code == stone);
	CHECK_FALSE(participant.reply(request.id, {1}).has_value());
	CHECK(session.hash() == before);
	CHECK(session.pending().value().id == request.id);
	const auto& selection = std::get<flow::DecisionRequest::CardSelectionDecision>(request.payload);
	REQUIRE(selection.candidates == std::vector{in_deck});
	REQUIRE(checked_status(participant.reply(request.id, {0})) == Status::WAITING);
	const auto location = participant.pending().value().value();
	CHECK(std::get<Request::DeckCard>(std::get<Request::FieldLocationDecision>(location.payload).card).code == stone);
	CHECK_FALSE(opponent.pending().value().has_value());
	CHECK_FALSE(participant.reply(request.id, {0}).has_value());
	REQUIRE(checked_status(participant.reply(location.id, {0})) == Status::WAITING);
	const auto position = participant.pending().value().value();
	CHECK(std::get<Request::DeckCard>(std::get<Request::MonsterPositionDecision>(position.payload).card).code == stone);
	CHECK_FALSE(opponent.pending().value().has_value());
	REQUIRE(checked_status(participant.reply(position.id, {0})) == Status::IDLE);
	CHECK(domain::zone_of(session.snapshot().value().state.cards.at(in_deck).placement) == domain::Zone::MONSTER);
}

TEST_CASE("flow::DuelSession 同一效果按抽卡批次选发,无法区分时保留原请求")
{
	using Status = flow::DuelSession::Status;
	using Order = flow::PlayerDecisionView::TriggerOrderDecision;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode pot{55144522}, watcher{70500060}, twice{70500074};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{plain_monster, quick_spell, pot, watcher, twice}).value();
	flow::DuelConfig config{};
	for (auto& deck: config.decks)
	{
		deck.assign(10, plain_monster);
	}
	flow::DuelSession session{77, cards, config};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& hand = setup.state.player_boards[0].selection_order;
	const auto spell = hand.at(0);
	auto& observer = setup.state.cards.at(setup.state.player_boards[1].selection_order.front());
	observer.code = watcher;
	observer.placement = domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK};
	flow::PlayerSession actor{session, first};
	flow::PlayerSession viewer{session, second};

	SUBCASE("同一链环内两次抽一的摘要相同,拒绝直接猜测下标")
	{
		setup.state.cards.at(spell).code = twice;
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {twice, 0}}})) == Status::WAITING);
		REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
		const auto pending = session.pending().value();
		REQUIRE(std::get<flow::DecisionRequest::TriggerOrderDecision>(pending.payload).candidates.size() == 3);
		CHECK_FALSE(actor.pending().value().has_value());
		const auto view = viewer.pending();
		REQUIRE_FALSE(view.has_value());
		CHECK(view.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		const auto rejected = viewer.reply(pending.id, {1});
		REQUIRE_FALSE(rejected.has_value());
		CHECK(rejected.error().reason == domain::RejectReason::UNSUPPORTED_DECISION_VIEW);
		CHECK(session.pending().value().id == pending.id);
		REQUIRE(checked_status(session.reply(second, pending.id, {})) == Status::IDLE);
	}

	SUBCASE("先抽一再抽二,按选择的批次回复生命值")
	{
		setup.state.cards.at(spell).code = pot;
		auto& response = setup.state.cards.at(hand.at(1));
		response.code = quick_spell;
		response.placement = domain::SpellTrapPlacement{domain::FieldColumn::C1, domain::Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup).has_value());
		REQUIRE(checked_status(session.start(flow::CatalogActionPayload{flow::ActivateAction{spell, {pot, 0}}})) == Status::WAITING);
		REQUIRE(checked_status(place_hand_spell(session)) == Status::WAITING);
		const auto chain = actor.pending().value().value();
		REQUIRE(checked_status(actor.reply(chain.id, {0})) == Status::WAITING);
		CHECK_FALSE(actor.pending().value().has_value());
		const auto pending = viewer.pending().value().value();
		const auto& order = std::get<Order>(pending.payload);
		REQUIRE(order.optional);
		REQUIRE(order.candidates.size() == 3);
		for (const auto& choice: order.candidates)
		{
			CHECK(choice.source.column == domain::FieldColumn::C2);
			CHECK(choice.event == dsl::TriggerSource{domain::EventCode::CARD_DRAWN});
			CHECK(choice.player == first);
		}
		CHECK(order.candidates[1].effect == order.candidates[2].effect);
		CHECK(order.candidates[1].chain_link == 2);
		CHECK(order.candidates[1].amount == 1);
		CHECK(order.candidates[2].chain_link == 1);
		CHECK(order.candidates[2].amount == 2);
		SUBCASE("仅选择第二环的抽一")
		{
			REQUIRE(checked_status(viewer.reply(pending.id, {1})) == Status::IDLE);
			CHECK(session.snapshot().value().state.player_boards[1].life_points == config.life_points + 1);
		}
		SUBCASE("先选第一环的抽二,次数用尽后跳过另一批")
		{
			REQUIRE(checked_status(viewer.reply(pending.id, {2, 1})) == Status::IDLE);
			CHECK(session.snapshot().value().state.player_boards[1].life_points == config.life_points + 2);
		}
	}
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
	flow::PlayerSession defending{session, defender};
	flow::PlayerSession attacking{session, attacker};
	const auto observe = [&](const domain::Player player, const std::optional<domain::FieldColumn> summoned = std::nullopt)
	{
		const auto request = (player == defender ? defending : attacking).pending().value().value();
		CHECK_FALSE((player == defender ? attacking : defending).pending().value().has_value());
		CHECK(request.player == player);
		const auto disclosures = session.take_disclosures();
		CHECK(disclosures.empty());
		for (auto* participant: {&defending, &attacking})
		{
			const auto view = participant->view(disclosures).value();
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
	REQUIRE(checked_status(session.start({source, std::nullopt})) == Status::WAITING);
	const auto response = observe(defender);
	CHECK(std::get<flow::DecisionRequest::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == spell);
	const auto& response_choice = std::get<Request::ChainResponseDecision>(response.payload).candidates.at(0);
	const flow::CardLocation back_row{defender, domain::Zone::SPELL_TRAP, placement.column, std::nullopt};
	CHECK(response_choice.source == back_row);
	CHECK(response_choice.effect.code == cry);
	REQUIRE(checked_status(defending.reply(response.id, {0})) == Status::WAITING);
	const auto selection = observe(defender);
	CHECK(std::get<flow::DecisionRequest::CardSelectionDecision>(session.pending()->payload).candidates == std::vector{target});
	const flow::CardLocation grave{defender, domain::Zone::GRAVEYARD, std::nullopt, 0};
	CHECK(std::get<Request::CardSelectionDecision>(selection.payload).candidates == Request::CardSelectionDecision::candidates_type{grave});
	REQUIRE(checked_status(defending.reply(selection.id, {0})) == Status::WAITING);
	const auto location = observe(defender);
	CHECK(std::get<flow::DecisionRequest::MonsterLocationDecision>(session.pending()->payload).card == target);
	const auto& zones = std::get<Request::FieldLocationDecision>(location.payload);
	CHECK(std::get<flow::CardLocation>(zones.card) == grave);
	REQUIRE(zones.candidates.size() == domain::total_field_columns);
	CHECK_FALSE(defending.reply(location.id, {zones.candidates.size()}).has_value());
	REQUIRE(checked_status(defending.reply(location.id, {0})) == Status::WAITING);
	const auto position = observe(defender);
	CHECK(std::get<flow::DecisionRequest::MonsterPositionDecision>(session.pending()->payload).card == target);
	const auto& positions = std::get<Request::MonsterPositionDecision>(position.payload);
	CHECK(std::get<flow::CardLocation>(positions.card) == grave);
	REQUIRE(positions.candidates.size() == 2);
	CHECK_FALSE(defending.reply(location.id, {0}).has_value());
	CHECK_FALSE(defending.reply(position.id, {}).has_value());
	REQUIRE(checked_status(defending.reply(position.id, {0})) == Status::WAITING);
	const auto replay = observe(attacker, zones.candidates.front().column);
	CHECK(std::get<flow::Handle>(std::get<flow::DecisionRequest::AttackReplayDecision>(session.pending()->payload).candidates.at(1)) == target);
	const auto& attack = std::get<Request::AttackReplayDecision>(replay.payload);
	const flow::CardLocation attacking_slot{attacker, domain::Zone::MONSTER, domain::FieldColumn::C1, std::nullopt};
	const flow::CardLocation summoned_slot{defender, domain::Zone::MONSTER, zones.candidates.front().column, std::nullopt};
	CHECK(attack.attacker == attacking_slot);
	const auto& choices = attack.candidates;
	REQUIRE(std::holds_alternative<execution::CancelAttack>(choices.at(0)));
	CHECK(std::get<flow::CardLocation>(choices.at(1)) == summoned_slot);
	REQUIRE(checked_status(attacking.reply(replay.id, {0})) == Status::IDLE);
	CHECK_FALSE(attacking.pending().value().has_value());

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
