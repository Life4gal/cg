#include <algorithm>
#include <array>
#include <ranges>

#include <cg/client/session.hpp>
#include <cg/service/match_driver.hpp>
#include <cg/flow/match_record.hpp>

#include "../support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Type = domain::NormalSummonType;
	using Summon = flow::action::NormalSummon;

	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode low{70500001}, spell{70500004}, high{70500006}, discount{70500008}, mixed{70500009};

	[[nodiscard]] auto hand(const std::size_t index) -> flow::CardLocation
	{
		return {.player = second, .zone = domain::Zone::HAND, .column = std::nullopt, .index = index};
	}

	[[nodiscard]] auto monster(const domain::Player player, const Column column) -> flow::CardLocation
	{
		return {.player = player, .zone = domain::Zone::MONSTER, .column = column, .index = std::nullopt};
	}
}

TEST_CASE("client::Session 本席手牌按实例选择,确认前可撤销取消,同轮拒绝后可重选")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{low, spell, high, discount}).value();
	flow::DuelConfig config{};
	config.first = second;
	for (auto& deck: config.decks)
	{
		deck.assign(10, low);
	}
	flow::MatchRecord record;
	service::MatchDriver driver{10, cards, config, record};
	client::Session client{10, second};
	const auto initial = driver.initialize().value();
	CHECK_FALSE(initial.first.actions.has_value());
	REQUIRE(initial.second.actions.has_value());
	CHECK(initial.second.actions->normal_summon_remaining);
	CHECK(initial.second.actions->normal_summons.empty());
	CHECK_FALSE(client.apply(initial.first));
	REQUIRE(client.apply(initial.second));
	CHECK(client.normal_summon_candidates().empty());
	REQUIRE(client.should_advance());
	CHECK_FALSE(client.choose(1));
	const auto advance = client.choose(0).value();
	CHECK(std::get<flow::action::AdvancePhase>(advance.action).destination == domain::Phase::STANDBY);
	CHECK_FALSE(client.should_advance());
	CHECK_FALSE(client.choose(0));

	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto& own = setup.state.player_boards[1].selection_order;
	setup.state.cards.at(own[1]).code = spell;
	setup.state.cards.at(own[2]).code = high;
	setup.state.cards.at(own[3]).code = discount;
	const auto update = driver.restore(setup).value();
	const auto& actions = update.second.actions.value();
	REQUIRE(actions.normal_summons.size() == 5);
	CHECK(actions.normal_summons[1].empty());
	CHECK(actions.normal_summons[2].front().tributes == 2);
	CHECK(actions.normal_summons[3].size() == 2);
	CHECK(driver.reconnect(second).value().actions == update.second.actions);
	CHECK_FALSE(driver.reconnect(first).value().actions.has_value());
	REQUIRE(client.apply(update.second));
	CHECK_FALSE(client.should_advance());
	CHECK(client.normal_summon_candidates() == std::vector{hand(0), hand(3), hand(4)});
	CHECK_FALSE(client.begin_normal_summon(hand(1), Type::SUMMON));
	CHECK_FALSE(client.begin_normal_summon(hand(2), Type::SET));
	REQUIRE(client.begin_normal_summon(hand(3), Type::SUMMON));
	CHECK(client.normal_summon_draft()->columns.size() == 5);
	CHECK_FALSE(client.confirm().has_value());
	REQUIRE(client.select_column(Column::C1));
	CHECK(client.undo());
	CHECK_FALSE(client.normal_summon_draft()->column.has_value());
	CHECK(client.cancel());
	CHECK_FALSE(client.confirm().has_value());
	CHECK(record.steps.size() == 2);

	REQUIRE(client.begin_normal_summon(hand(4), Type::SET));
	REQUIRE(client.select_column(Column::C3));
	const auto request = client.confirm().value();
	CHECK(request.id == flow::ActionId{10, actions.id.revision});
	CHECK(std::get<Summon>(request.action) == Summon{hand(4), Column::C3, {}, Type::SET});
	CHECK(client.submitting());
	CHECK_FALSE(client.confirm().has_value());
	CHECK_FALSE(client.cancel());
	CHECK_FALSE(client.undo());
	CHECK_FALSE(client.begin_normal_summon(hand(0), Type::SET));
	CHECK_FALSE(client.select_column(Column::C1));
	CHECK(client.apply(driver.reconnect(second).value()));
	CHECK(client.submitting());
	const auto invalid = driver.start(second, request.id, Summon{hand(5), Column::C3, {}, Type::SET});
	REQUIRE_FALSE(invalid.has_value());
	const auto rejected = std::unexpected{service::PlayerError{invalid.error().reason}};
	CHECK_FALSE(client.resolve(request.request + 1, rejected));
	REQUIRE(client.resolve(request.request, rejected));
	CHECK_FALSE(client.submitting());
	CHECK(client.normal_summon_draft()->column == Column::C3);
	REQUIRE(client.select_column(Column::C4));
	const auto retry = client.confirm().value();
	CHECK(retry.request != request.request);
	CHECK_FALSE(client.resolve(request.request, rejected));
	CHECK(client.submitting());

	CHECK_FALSE(driver.start(first, retry.id, retry.action).has_value());
	CHECK_FALSE(driver.start(second, {11, actions.id.revision}, retry.action).has_value());
	CHECK_FALSE(driver.start(second, {10, actions.id.revision + 1}, retry.action).has_value());
	CHECK(driver.reconnect(second).value().actions == actions);
	CHECK(record.steps.size() == 2);
	const auto result = driver.start(second, retry.id, retry.action).value();
	CHECK_FALSE(driver.start(second, retry.id, retry.action).has_value());
	REQUIRE(client.resolve(retry.request, {}));
	CHECK_FALSE(client.resolve(retry.request, rejected));
	CHECK_FALSE(client.begin_normal_summon(hand(0), Type::SET));
	REQUIRE(client.apply(result.second));
	CHECK_FALSE(client.submitting());
	CHECK_FALSE(client.current()->actions->normal_summon_remaining);
	CHECK(client.current()->actions->normal_summons.empty());
	CHECK(client.normal_summon_candidates().empty());
	CHECK_FALSE(client.apply(update.second));
	CHECK(record.steps.size() == 3);
	const auto final = driver.snapshot().value();
	CHECK(final.state.cards.at(own[4]).placement == domain::Placement{domain::MonsterPlacement{Column::C4, Position::FACE_DOWN_DEFENSE}});
	CHECK(domain::zone_of(final.state.cards.at(own[0]).placement) == domain::Zone::HAND);
	CHECK(flow::MatchReplay::run(11, cards, record).value()->hash() == driver.hash());
}

TEST_CASE("client::Session 满场上级召唤按已选祭品筛选下一步,隐藏身份不影响单席结果")
{
	constexpr domain::CardCode cyber{70095154}, alternative{38517737};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{low, high, mixed, discount, cyber, alternative}).value();
	flow::DuelConfig config{};
	config.first = second;
	config.hand_size = 12;
	for (auto& deck: config.decks)
	{
		deck.assign(16, low);
	}
	flow::MatchRecord record;
	service::MatchDriver driver{20, cards, config, record};
	REQUIRE(driver.initialize().has_value());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_2;
	const auto& own = setup.state.player_boards[1].selection_order;
	const auto& other = setup.state.player_boards[0].selection_order;
	auto& instances = setup.state.cards;
	for (const auto [index, column]: domain::field_columns | std::views::enumerate)
	{
		instances.at(own[index]).placement = domain::MonsterPlacement{column, Position::FACE_DOWN_DEFENSE};
	}
	instances.at(own[5]).placement = domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK};
	instances.at(own[6]).code = mixed;
	instances.at(own[7]).code = high;
	instances.at(own[8]).code = cyber;
	instances.at(own[9]).code = alternative;
	instances.at(own[10]).code = discount;
	instances.at(other[0]).placement = domain::MonsterPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
	instances.at(other[1]).placement = domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK};
	const auto update = driver.restore(setup).value();
	const auto& actions = update.second.actions.value();
	CHECK(actions.normal_summons.at(3).empty());
	CHECK(actions.normal_summons.at(4).size() == 1);
	client::Session client{20, second};
	REQUIRE(client.apply(update.second));
	CHECK(client.normal_summon_candidates() == std::vector{hand(0), hand(1), hand(2), hand(4)});
	const auto own2 = monster(second, Column::C2);
	const auto enemy = monster(first, Column::C2);
	const flow::CardLocation extra{std::nullopt, domain::Zone::EXTRA_MONSTER, Column::EX1, std::nullopt};
	REQUIRE(client.begin_normal_summon(hand(2), Type::SET));
	CHECK_FALSE(client.toggle_tribute(extra));
	CHECK_FALSE(client.toggle_tribute(enemy));
	REQUIRE(client.toggle_tribute(own2));
	CHECK(client.normal_summon_draft()->columns == std::vector{Column::C2});
	CHECK_FALSE(client.confirm().has_value());
	REQUIRE(client.select_column(Column::C2));
	CHECK(client.toggle_tribute(own2));
	CHECK_FALSE(client.normal_summon_draft()->column.has_value());
	CHECK(client.normal_summon_draft()->tributes.empty());
	CHECK(client.cancel());

	REQUIRE(client.begin_normal_summon(hand(0), Type::SUMMON));
	const auto candidates = client.normal_summon_draft()->candidates;
	REQUIRE(candidates.size() == 8);
	REQUIRE(client.toggle_tribute(enemy));
	CHECK(client.normal_summon_draft()->candidates.size() == 5);
	CHECK_FALSE(client.toggle_tribute(extra));
	CHECK_FALSE(client.select_column(Column::C2));
	REQUIRE(client.toggle_tribute(own2));
	CHECK(client.normal_summon_draft()->tributes == std::vector{enemy, own2});
	CHECK(client.normal_summon_draft()->columns == std::vector{Column::C2});
	REQUIRE(client.undo());
	CHECK(client.normal_summon_draft()->tributes == std::vector{enemy});
	REQUIRE(client.toggle_tribute(own2));
	REQUIRE(client.select_column(Column::C2));
	const auto submission = client.confirm().value();
	CHECK(std::get<Summon>(submission.action) == Summon{hand(0), Column::C2, {enemy, own2}, Type::SUMMON});
	CHECK_FALSE(client.toggle_tribute(own2));

	// 只改变对方手牌和里侧怪兽的身份,恢复导致轮次更新
	instances.at(other[0]).code = high;
	instances.at(other[2]).code = mixed;
	const auto changed = driver.restore(setup).value();
	CHECK(changed.second.actions->normal_summons == actions.normal_summons);
	REQUIRE(client.apply(changed.second));
	CHECK_FALSE(client.submitting());
	CHECK_FALSE(client.resolve(submission.request, {}));
	CHECK_FALSE(client.apply(update.second));
	REQUIRE(client.begin_normal_summon(hand(0), Type::SUMMON));
	CHECK(client.normal_summon_draft()->candidates == candidates);
	REQUIRE(client.toggle_tribute(enemy));
	REQUIRE(client.toggle_tribute(own2));
	REQUIRE(client.select_column(Column::C2));
	const auto retry = client.confirm().value();
	CHECK(retry.action == submission.action);
	CHECK_FALSE(driver.start(second, submission.id, submission.action).has_value());
	const auto reject = [&](const Summon& summon)
	{
		CHECK_FALSE(driver.start(second, retry.id, summon).has_value());
	};
	const flow::CardLocation other_extra{std::nullopt, domain::Zone::EXTRA_MONSTER, Column::EX2, std::nullopt};
	reject({hand(0), Column::C2, {own2, own2}, Type::SUMMON});
	reject({hand(0), Column::C2, {own2, hand(1)}, Type::SUMMON});
	reject({hand(0), Column::C2, {own2, monster(first, Column::C3)}, Type::SUMMON});
	reject({hand(0), Column::C2, {extra, enemy}, Type::SUMMON});
	reject({hand(1), Column::C2, {own2, other_extra}, Type::SUMMON});
	reject({hand(0), static_cast<Column>(99), {own2, enemy}, Type::SUMMON});
	reject({hand(0), Column::C2, {own2, {first, domain::Zone::EXTRA_MONSTER, Column::EX2, {}}}, Type::SUMMON});
	reject({{first, domain::Zone::HAND, {}, 0}, Column::C2, {own2, enemy}, Type::SUMMON});
	CHECK(record.steps.size() == 3);
	CHECK(driver.reconnect(second).value().actions == changed.second.actions);
	REQUIRE(driver.start(second, retry.id, retry.action).has_value());
	CHECK(flow::MatchReplay::run(21, cards, record).value()->hash() == driver.hash());
	REQUIRE(client.apply(driver.restore(setup).value().second));
	REQUIRE(client.begin_normal_summon(hand(1), Type::SET));
	REQUIRE(client.toggle_tribute(extra));
	REQUIRE(client.apply(driver.restore(setup).value().second));
	CHECK_FALSE(client.normal_summon_draft() != nullptr);
	CHECK_FALSE(client.confirm().has_value());

	// 共享格位没有席位字段,按实际控制者和列规范化后记录
	const auto id = client.current()->actions->id;
	REQUIRE(driver.start(second, id, Summon{hand(0), Column::C2, {other_extra, own2}, Type::SET}).has_value());
	const auto& action = std::get<flow::DuelAction>(record.steps.back().input);
	CHECK(std::get<flow::NormalSummonAction>(action).tributes == flow::handles_type{own[1], other[1]});
	CHECK(flow::MatchReplay::run(22, cards, record).value()->hash() == driver.hash());
}

TEST_CASE("client::Session 召唤进入真实待答时双方失去主动操作,迟到的提交结果不能恢复旧轮次")
{
	constexpr domain::CardCode negate{70500018};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{low, negate}).value();
	flow::DuelConfig config{};
	config.decks[0].assign(10, low);
	config.decks[1].assign(10, negate);
	service::MatchDriver driver{30, cards, config};
	REQUIRE(driver.initialize().has_value());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	const auto trap = setup.state.player_boards[1].selection_order.front();
	setup.state.cards.at(trap).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	const auto initial = driver.restore(setup).value();
	client::Session left{30, first};
	client::Session right{30, second};
	client::Session other{31, first};
	CHECK_FALSE(other.apply(initial.first));
	REQUIRE(left.apply(initial.first));
	REQUIRE(right.apply(initial.second));
	CHECK(right.normal_summon_candidates().empty());
	REQUIRE(left.begin_normal_summon(left.normal_summon_candidates().at(0), Type::SUMMON));
	REQUIRE(left.select_column(Column::C1));
	const auto request = left.confirm().value();
	const auto waiting = driver.start(first, request.id, request.action).value();
	REQUIRE(waiting.first.status == flow::SessionStatus::WAITING);
	CHECK_FALSE(driver.start(first, request.id, request.action).has_value());
	CHECK_FALSE(waiting.first.actions.has_value());
	CHECK_FALSE(waiting.second.actions.has_value());
	REQUIRE(left.apply(waiting.first));
	REQUIRE(right.apply(driver.reconnect(second).value()));
	CHECK_FALSE(left.resolve(request.request, std::unexpected{service::PlayerError{domain::RejectReason::INVALID_TARGET}}));
	CHECK_FALSE(left.apply(initial.first));
	CHECK(left.normal_summon_draft() == nullptr);
	CHECK(left.normal_summon_candidates().empty());
	const auto& question = right.current()->pending.value().value();
	CHECK(std::holds_alternative<flow::PlayerDecisionView::ChainResponseDecision>(question.payload));
	const auto after = driver.reply(second, question.id, {}).value();
	REQUIRE(left.apply(after.first));
	CHECK_FALSE(left.current()->actions.value().normal_summon_remaining);
}

TEST_CASE("client::Session 主动特召按本席实例完成手续,确认后才展示和询问神之宣告")
{
	using Special = flow::action::SpecialSummon;
	constexpr domain::CardCode alternative{38517737}, white{89631139}, cyber{70095154}, judgment{41420027};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{alternative, white, cyber, judgment}).value();
	flow::DuelConfig config{};
	config.first = second;
	for (auto& deck: config.decks)
	{
		deck.assign(12, white);
	}
	flow::MatchRecord record;
	service::MatchDriver driver{50, cards, config, record};
	REQUIRE(driver.initialize().has_value());
	auto setup = driver.snapshot().value();
	setup.phase = domain::Phase::MAIN_1;
	setup.normal_summoned = true;
	const auto& own = setup.state.player_boards[1].selection_order;
	const auto& other = setup.state.player_boards[0].selection_order;
	auto& instances = setup.state.cards;
	instances.at(own[0]).code = alternative;
	instances.at(own[1]).code = alternative;
	instances.at(own[4]).code = cyber;
	instances.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
	instances.at(other[1]).code = judgment;
	instances.at(other[1]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	client::Session actor{50, second};

	SUBCASE("选卡不足或没有空位时排除无法完成的路线")
	{
		instances.at(own[2]).code = judgment;
		instances.at(own[3]).code = judgment;
		REQUIRE(actor.apply(driver.restore(setup).value().second));
		CHECK(actor.special_summon_candidates() == std::vector{hand(4)});
		REQUIRE(actor.begin_special_summon(hand(4)));
		CHECK(actor.special_summon_draft()->destinations.size() == 5);
		REQUIRE(actor.select_column(Column::C1));
		REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
		const auto request = actor.confirm().value();
		const auto& input = std::get<Special>(request.action);
		CHECK(std::get<Special::inputs_type>(input.parameters).groups.empty());
		CHECK(input.route == dsl::SpecialSummonRoute{dsl::EffectRef{cyber, 0}});

		instances.at(own[2]).code = white;
		auto& deck = setup.state.player_boards[1].deck_zones;
		for (const auto column: domain::field_columns)
		{
			instances.at(deck.back()).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
			deck.pop_back();
		}
		REQUIRE(actor.apply(driver.restore(setup).value().second));
		CHECK_FALSE(actor.submitting());
		CHECK(actor.special_summon_draft() == nullptr);
		CHECK(actor.special_summon_candidates().empty());
		CHECK_FALSE(driver.start(second, request.id, request.action).has_value());
	}

	SUBCASE("取消、改选和重试只提交一次完整动作")
	{
		const auto update = driver.restore(setup).value();
		REQUIRE_FALSE(update.first.actions.has_value());
		REQUIRE(actor.apply(update.second));
		CHECK(actor.normal_summon_candidates().empty());
		CHECK(actor.special_summon_candidates() == std::vector{hand(0), hand(1), hand(4)});
		const auto before = driver.hash();
		CHECK_FALSE(actor.begin_special_summon(hand(2)));
		REQUIRE(actor.begin_special_summon(hand(1)));
		CHECK(actor.special_summon_draft()->candidates == std::vector{hand(2), hand(3)});
		CHECK_FALSE(actor.select_column(Column::C1));
		CHECK_FALSE(actor.toggle_input(hand(0)));
		REQUIRE(actor.toggle_input(hand(2)));
		CHECK_FALSE(actor.toggle_input(hand(3)));
		REQUIRE(actor.select_column(Column::C1));
		CHECK_FALSE(actor.confirm());
		CHECK_FALSE(actor.select_position(Position::FACE_DOWN_DEFENSE));
		REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
		REQUIRE(actor.undo());
		CHECK_FALSE(actor.special_summon_draft()->position);
		REQUIRE(actor.undo());
		CHECK_FALSE(actor.special_summon_draft()->destination);
		REQUIRE(actor.undo());
		CHECK(actor.special_summon_draft()->destinations.empty());
		REQUIRE(actor.cancel());
		CHECK(actor.special_summon_draft() == nullptr);
		CHECK(driver.reconnect(first).value().view.disclosures.empty());
		REQUIRE(actor.begin_special_summon(hand(1)));
		REQUIRE(actor.toggle_input(hand(2)));
		REQUIRE(actor.toggle_input(hand(2)));
		REQUIRE(actor.toggle_input(hand(3)));
		REQUIRE(actor.apply(driver.reconnect(second).value()));
		REQUIRE(actor.select_column(Column::C2));
		REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
		const auto request = actor.confirm().value();
		CHECK(request.id == flow::ActionId{50, update.second.actions->id.revision});
		CHECK_FALSE(actor.confirm());
		CHECK_FALSE(actor.cancel());
		CHECK_FALSE(actor.toggle_input(hand(3)));
		CHECK_FALSE(driver.start(first, request.id, request.action));
		static_assert(!std::is_constructible_v<flow::PlayerAction, std::size_t>);
		auto invalid = std::get<Special>(request.action);
		std::get<Special::inputs_type>(invalid.parameters).groups = {{hand(5)}};
		const auto rejected = driver.start(second, request.id, invalid);
		REQUIRE_FALSE(rejected);
		REQUIRE(actor.resolve(request.request, std::unexpected{service::PlayerError{rejected.error().reason}}));
		CHECK(actor.special_summon_draft()->selected == std::vector{hand(3)});
		CHECK(driver.hash() == before);
		CHECK(record.steps.size() == 2);

		const auto retry = actor.confirm().value();
		const auto result = driver.start(second, retry.id, retry.action).value();
		CHECK_FALSE(driver.start(second, retry.id, retry.action));
		CHECK(record.steps.size() == 3);
		const auto& action = std::get<flow::SpecialSummonAction>(std::get<flow::DuelAction>(record.steps.back().input));
		CHECK(action.card == own[1]);
		REQUIRE(std::get<flow::SpecialSummonAction::input_type>(action.parameters).groups.size() == 1);
		CHECK(std::get<flow::SpecialSummonAction::input_type>(action.parameters).groups.front() == std::vector{own[3]});
		CHECK(result.second.view.disclosures.empty());
		REQUIRE(result.first.view.disclosures.size() == 1);
		CHECK(result.first.view.disclosures.front().cards == std::vector{white});
		REQUIRE(actor.apply(result.second));
		CHECK_FALSE(actor.apply(update.second));
		client::Session opponent{50, first};
		REQUIRE(opponent.apply(driver.reconnect(first).value()));
		CHECK(opponent.current()->view.disclosures.empty());
		REQUIRE(opponent.pending());
		CHECK_FALSE(opponent.should_pass(client::Timing::AUTO));
		CHECK(opponent.should_pass(client::Timing::OFF));
		const auto after = driver.reply(first, opponent.pending()->id, {}).value();
		REQUIRE(actor.apply(after.second));
		CHECK(actor.special_summon_candidates().empty());
		CHECK(flow::MatchReplay::run(51, cards, record).value()->hash() == driver.hash());
	}
}

TEST_CASE("client::Session 自动时点只放过零连锁无提示的响应,关闭时点保留必要待答")
{
	using Decision = flow::PlayerDecisionView;
	using Timing = client::Timing;
	client::Session session{40, first};
	CHECK_FALSE(session.should_pass(Timing::OFF));
	service::PlayerUpdate update{};
	update.status = flow::SessionStatus::WAITING;
	update.view.initialized = true;
	update.view.viewer = first;
	const auto check = [&](Decision::Payload question, const bool automatic, const bool off)
	{
		update.pending = Decision{{40, 1}, first, std::move(question)};
		REQUIRE(session.apply(update));
		CHECK_FALSE(session.should_pass(Timing::ON));
		CHECK(session.should_pass(Timing::AUTO) == automatic);
		CHECK(session.should_pass(Timing::OFF) == off);
	};
	check(Decision::ChainResponseDecision{0, domain::EffectSpeed::QUICK, false, {}}, true, true);
	check(Decision::ChainResponseDecision{0, domain::EffectSpeed::QUICK, true, {}}, false, true);
	check(Decision::ChainResponseDecision{1, domain::EffectSpeed::QUICK, false, {}}, false, true);
	check(Decision::TriggerOrderDecision{true, {}}, false, true);
	check(Decision::TriggerOrderDecision{false, {}}, false, false);
	check(Decision::CardSelectionDecision{0, 1, {}}, false, false);
	check(Decision::AttackReplayDecision{}, false, false);
	check(Decision::FieldLocationDecision{}, false, false);
	check(Decision::MonsterPositionDecision{}, false, false);
}
