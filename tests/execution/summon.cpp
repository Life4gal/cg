#include <cg/execution/summon/synchro_summon_rules.hpp>
#include <cg/execution/summon/link_summon_rules.hpp>

#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

TEST_CASE("execution::EffectExecutor D1 祭司只在自身召唤成功时回收光属性一星调整")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode stone{79814787};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{priest, stone});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& previous = world.create_card(player, priest);
	auto& summoned = world.create_card(player, priest);
	auto& tuner = world.create_card(player, stone);
	modify.place(previous, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(summoned, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, summoned};
	const auto triggered = executor.collect_triggered(window, player);
	REQUIRE(triggered.size() == 1);
	CHECK(triggered.front().instance.card() == summoned);
	execution::Chain chain{};
	// 触发条件成立,墓地没有合法对象时仍不能入链
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	CHECK(chain.empty());
	CHECK(selector.calls == 0);
	modify.move_to_graveyard(tuner, {domain::Reason::RULE});
	window.current = false;
	CHECK(executor.collect_triggered(window, player).empty());
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	REQUIRE(chain.size() == 1);
	REQUIRE(executor.resolve(chain).has_value());
	CHECK(state::zone_of(tuner) == domain::Zone::HAND);
}

TEST_CASE("execution::EffectExecutor 青色眼睛的贤士只响应自身通常召唤")
{
	constexpr domain::CardCode sage{8240199};
	constexpr domain::CardCode stone{71039903};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{sage, stone});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& first_sage = world.create_card(player, sage);
	auto& another_monster = world.create_card(player, stone);
	auto& deck_stone = world.create_card(player, stone);
	modify.place(first_sage, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(another_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_deck_top(deck_stone, {domain::Reason::RULE});

	const execution::EventWindow other_summon{domain::EventCode::NORMAL_SUMMON_SUCCESS, another_monster};
	CHECK(executor.collect_triggered(other_summon, player).empty());

	auto& second_sage = world.create_card(player, sage);
	modify.place(second_sage, domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK});
	const execution::EventWindow sage_summon{domain::EventCode::NORMAL_SUMMON_SUCCESS, second_sage};
	const auto triggered = executor.collect_triggered(sage_summon, player);
	REQUIRE(triggered.size() == 1);
	CHECK(triggered.front().instance.card() == second_sage);
}

namespace
{
	class SummonSelector final : public TestSelector
	{
	public:
		std::vector<execution::Group> offered{};
		std::size_t locations{};
		std::size_t positions{};
		const state::CardInstance* monster{};
		std::optional<domain::Position> position{domain::Position::FACE_UP_DEFENSE};

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			offered.emplace_back(decision.candidates.begin(), decision.candidates.end());
			return TestSelector::select_cards(decision);
		}

		[[nodiscard]] auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::AnyMonsterLocation> override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK_FALSE(decision.candidates.empty());
			CHECK(std::ranges::all_of(decision.candidates, [](const auto& slot) noexcept { return std::holds_alternative<domain::MonsterLocation>(slot); }));
			monster = &decision.card.instance();
			++locations;
			return decision.candidates.empty() ? std::nullopt : std::optional{decision.candidates.back()};
		}

		[[nodiscard]] auto select_monster_position(const execution::MonsterPositionDecision& decision) noexcept -> std::optional<domain::Position> override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK(monster == &decision.card.instance());
			CHECK(locations == 1);
			CHECK(state::zone_of(decision.card) != domain::Zone::MONSTER);
			constexpr std::array expected{domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE};
			CHECK(std::ranges::equal(decision.candidates, expected));
			++positions;
			return position;
		}
	};
}

TEST_CASE("execution::EffectExecutor D1 祭司以自身支付代价,送墓与特殊召唤同时处理")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode alternative{38517737};
	constexpr domain::CardCode dragon{89631139};
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::MonsterPlacement slot{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{priest, spirit, fusion, dragon, alternative});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = priest, .index = 1});
	REQUIRE(definition != nullptr);
	const auto& effect = std::get<dsl::ActivatedEffect>(definition->body);

	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& other = world.create_card(player, priest);
	auto& source = world.create_card(player, priest);
	modify.move_to_graveyard(other, {domain::Reason::RULE});
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	execution::Context context{player, source};
	auto target_code = spirit;
	auto candidate_code = spirit;
	bool no_target = false;
	bool lost_target = false;
	bool lost_candidate = false;
	SUBCASE("没有合法对象时不支付代价")
	{
		no_target = true;
	}
	SUBCASE("排除刚送墓的实例,保留另一张同名卡") {}
	SUBCASE("问答18317,送墓的亚白龙以外的同名卡可以苏生")
	{
		target_code = alternative;
		candidate_code = alternative;
	}
	SUBCASE("主要怪兽区已满,送墓对象后腾出空位")
	{
		for (const auto column: domain::field_columns | std::views::drop(1))
		{
			modify.place(world.create_card(player, dragon), domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK});
		}
	}
	SUBCASE("普通青眼白龙不要求正规召唤经历")
	{
		candidate_code = dragon;
	}
	SUBCASE("正规融合召唤后送墓的究极龙可以苏生")
	{
		candidate_code = fusion;
	}
	SUBCASE("对象离场再回来,不再送墓和苏生")
	{
		lost_target = true;
	}
	SUBCASE("苏生候选离开墓地,仍送墓但不能苏生原对象")
	{
		lost_candidate = true;
	}
	auto& target = world.create_card(player, target_code);
	modify.place(target, slot);
	// 即使场上的对象本身是青眼,发动前墓地也须有可苏生的青眼
	CHECK(executor.can_activate(effect, context).rejected());
	auto& improper = world.create_card(player, fusion);
	modify.move_to_graveyard(improper, {domain::Reason::RULE});
	CHECK(executor.can_activate(effect, context).rejected());

	auto& candidate = world.create_card(player, candidate_code);
	constexpr domain::MonsterPlacement second{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK};
	if (candidate_code == alternative)
	{
		// 两张亚白龙都已用自身手续特殊召唤,只有正在处理的对象须被排除
		modify.place(candidate, second);
		for (auto* card: {&target, &candidate})
		{
			modify.set_summon_record(*card, {domain::CardSubtype::SPECIAL_SUMMON}, player, domain::SummonMethod::RULE_SPECIAL, domain::HandPlacement{}, {});
		}
	}
	if (candidate_code == fusion)
	{
		modify.place(candidate, second);
		modify.set_summon_record(candidate, {domain::CardSubtype::FUSION}, player, domain::SummonMethod::FUSION, domain::ExtraDeckPlacement{}, {});
	}
	modify.move_to_graveyard(candidate, {domain::Reason::RULE});
	if (no_target)
	{
		modify.move_to_hand(target, {domain::Reason::RULE});
		CHECK_FALSE(executor.activate(effect, context));
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(selector.offered.empty());
		return;
	}
	REQUIRE(executor.can_activate(effect, context).feasible());
	CHECK(selector.offered.empty());
	REQUIRE(executor.activate(effect, context));
	CHECK(state::zone_of(source) == domain::Zone::DECK);
	CHECK(source.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(state::zone_of(other) == domain::Zone::GRAVEYARD);
	CHECK(selector.offered.size() == 1);
	REQUIRE(context.pending_events.size() == 1);
	CHECK(context.pending_events.front().payload.sole_card() == &source);
	CHECK(context.pending_events.front().stage == execution::PendingEvent::Stage::ACTIVATION);
	if (lost_target)
	{
		modify.move_to_hand(target, {domain::Reason::RULE});
		modify.place(target, slot);
	}
	if (lost_candidate)
	{
		modify.move_to_hand(candidate, {domain::Reason::RULE});
	}
	REQUIRE(executor.resolve_effect(effect, context).has_value());
	CHECK(state::zone_of(target) == (lost_target ? domain::Zone::MONSTER : domain::Zone::GRAVEYARD));
	if (lost_target || lost_candidate)
	{
		CHECK(selector.offered.size() == 1);
		CHECK(context.pending_events.size() == (lost_target ? 1 : 2));
		CHECK(state::zone_of(candidate) == (lost_candidate ? domain::Zone::HAND : domain::Zone::GRAVEYARD));
		return;
	}
	REQUIRE(selector.offered.size() == 2);
	REQUIRE(selector.offered.back().size() == 1);
	CHECK(&selector.offered.back().begin()->get() == &candidate);
	CHECK(state::zone_of(candidate) == domain::Zone::MONSTER);
	CHECK(domain::is_face_up_defense(candidate.placement()));
	CHECK(selector.positions == 1);
	REQUIRE(context.pending_events.size() == 3);
	CHECK(context.pending_events[1].code == domain::EventCode::SENT_TO_GRAVEYARD);
	CHECK_FALSE(context.pending_events[1].same_batch);
	CHECK(context.pending_events[2].code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
	CHECK(context.pending_events[2].same_batch);
}

TEST_CASE("execution::EffectExecutor D2 死者苏生在自身链环处理时重查空位与对象关联")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode cry{87025064};
	constexpr domain::CardCode dragon{89631139};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, cry, dragon});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	for (const auto column: domain::field_columns | std::views::drop(1))
	{
		modify.place(world.create_card(player, dragon), domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK});
	}
	auto& spell = world.create_card(player, reborn);
	modify.place(spell, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	auto& target = world.create_card(domain::Player::SECOND, dragon);
	modify.move_to_graveyard(target, {domain::Reason::RULE});
	execution::Chain chain{};
	REQUIRE(executor.commit_link(chain, {player, domain::EffectSpeed::NORMAL, spell, {.code = reborn, .index = 0}, {player, spell}}).feasible());
	CHECK(selector.calls == 1);
	SUBCASE("银龙的轰咆占用最后一格,只有第二环特殊召唤成功")
	{
		auto& response = world.create_card(player, cry);
		modify.place(response, domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
		auto& other = world.create_card(player, dragon);
		modify.move_to_graveyard(other, {domain::Reason::RULE});
		REQUIRE(executor.commit_link(chain, {player, domain::EffectSpeed::QUICK, response, {.code = cry, .index = 0}, {player, response}}).feasible());
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(selector.calls == 2);
		CHECK(state::zone_of(other) == domain::Zone::MONSTER);
		CHECK(selector.locations == 1);
		CHECK(selector.positions == 1);
		const auto& events = chain.back().context().pending_events;
		REQUIRE(events.size() == 1);
		CHECK(events.front().code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
		CHECK(events.front().payload.sole_card() == &other);
	}
	SUBCASE("对象离墓后回到墓地,不重新选卡")
	{
		modify.move_to_hand(target, {domain::Reason::EFFECT});
		modify.move_to_graveyard(target, {domain::Reason::EFFECT});
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(selector.calls == 1);
		CHECK(selector.locations == 0);
		CHECK(selector.positions == 0);
	}
	CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
	CHECK(chain.front().context().pending_events.empty());
}

TEST_CASE("execution::EffectExecutor D2 死者苏生先决定落点,再由发动方选择合法表示")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode link{70200020};
	constexpr auto player = domain::Player::FIRST;
	const TempDirectory directory{"cg-interp-reborn"};
	write_script(
		directory.path(),
		"70200020.json",
		R"({"identity":{"monster":{"attribute":"EARTH","race":"CYBERSE","attack":1000,"link_marker":["BOTTOM"]}},"effects":[]})"
	);
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, dragon, link});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = reborn, .index = 0});
	REQUIRE(definition != nullptr);
	const auto& effect = std::get<dsl::ActivatedEffect>(definition->body);
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& spell = world.create_card(player, reborn);
	modify.place(spell, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	auto code = dragon;
	SUBCASE("表侧守备表示苏生对方怪兽") {}
	SUBCASE("链接怪兽直接攻击表示")
	{
		code = link;
	}
	SUBCASE("拒绝非法表示")
	{
		selector.position = domain::Position::FACE_DOWN_DEFENSE;
	}
	SUBCASE("必须选择时不能放弃")
	{
		selector.position.reset();
	}
	auto& target = world.create_card(domain::Player::SECOND, code);
	if (code == link)
	{
		modify.place(target, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.set_summon_record(target, {domain::CardSubtype::LINK}, domain::Player::SECOND, domain::SummonMethod::LINK, domain::ExtraDeckPlacement{}, {});
	}
	modify.move_to_graveyard(target, {domain::Reason::RULE});
	execution::Context context{player, spell};
	REQUIRE(executor.activate(effect, context));
	const auto before = world.hash();
	auto scratch = context;
	scratch.mode = execution::InvokeMode::DRY_RUN;
	REQUIRE(executor.resolve_effect(effect, scratch).has_value());
	CHECK(world.hash() == before);
	CHECK(selector.locations == 0);
	CHECK(selector.positions == 0);
	CHECK(scratch.pending_events.empty());

	const auto resolved = executor.resolve_effect(effect, context);
	CHECK(selector.calls == 1);
	CHECK(selector.locations == 1);
	CHECK(selector.positions == (code == link ? 0 : 1));
	CHECK(selector.monster == &target);
	if (selector.position != domain::Position::FACE_UP_DEFENSE)
	{
		CHECK_FALSE(resolved.has_value());
		CHECK(world.hash() == before);
		CHECK(context.pending_events.empty());
		return;
	}
	REQUIRE(resolved.has_value());
	CHECK(target.controller() == player);
	REQUIRE(state::zone_of(target) == domain::Zone::MONSTER);
	const auto& placement = std::get<domain::MonsterPlacement>(target.placement());
	CHECK(placement.column == domain::field_columns.back());
	CHECK(placement.position == (code == link ? domain::Position::FACE_UP_ATTACK : domain::Position::FACE_UP_DEFENSE));
	REQUIRE(context.pending_events.size() == 1);
	CHECK(context.pending_events.front().code == domain::EventCode::SPECIAL_SUMMON_SUCCESS);
	CHECK(context.pending_events.front().payload.sole_card() == &target);
}

TEST_CASE("execution::EffectExecutor D2 巨大老鼠只以攻击表示特殊召唤,不选择表示形式")
{
	constexpr domain::CardCode rat{97017120};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{rat});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect({.code = rat, .index = 0});
	REQUIRE(definition != nullptr);
	state::State world{};
	state::Modify modify{world};
	SummonSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, rat);
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	auto& other = world.create_card(player, rat);
	modify.move_to_deck_top(other, {domain::Reason::RULE});
	execution::Context context{player, source};
	REQUIRE(executor.resolve_effect(std::get<dsl::ActivatedEffect>(definition->body), context).has_value());
	CHECK(selector.calls == 1);
	CHECK(selector.locations == 1);
	CHECK(selector.positions == 0);
	CHECK(domain::is_face_up_attack(other.placement()));
}

TEST_CASE("execution::EffectExecutor C1 神之宣告的召唤无效、破坏与送墓各登记一次")
{
	constexpr domain::CardCode judgment{41420027};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{judgment, dragon});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& monster = world.create_card(domain::Player::FIRST, dragon);
	auto& trap = world.create_card(domain::Player::SECOND, judgment);
	modify.place(monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	// 直接结算已成立的链环,不包含连锁结束后神之宣告自身的规则送墓
	const execution::EventWindow declared{domain::EventCode::NORMAL_SUMMON_DECLARED, monster};
	execution::Chain chain{};
	chain.emplace_back(trap.controller(), domain::EffectSpeed::COUNTER, trap, dsl::EffectRef{.code = judgment, .index = 0}, execution::Context{trap.controller(), trap, declared});
	REQUIRE(executor.resolve(chain).has_value());
	const auto& context = chain.front().context();
	CHECK(context.pending_actions.empty());
	constexpr std::array expected
	{
			domain::EventCode::NORMAL_SUMMON_NEGATED,
			domain::EventCode::DESTROYED,
			domain::EventCode::EFFECT_DESTROYED,
			domain::EventCode::SENT_TO_GRAVEYARD,
	};
	CHECK(std::ranges::equal(context.pending_events, expected, {}, &execution::PendingEvent::code));
	for (const auto& event: context.pending_events)
	{
		CHECK(event.payload.sole_card() == &monster);
	}
}

TEST_CASE("execution::EffectExecutor C4 白色灵龙按建链顺序解放,按结算顺序特殊召唤")
{
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode dragon{89631139};
	constexpr dsl::EffectRef effect{.code = spirit, .index = 1};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spirit, dragon});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto& activated = std::get<dsl::ActivatedEffect>(definition->body);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	execution::Chain chain{};
	state::reference_slots_type sources{};
	state::reference_slots_type summoned{};
	for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
	{
		auto& source = world.create_card(player, spirit);
		auto& target = world.create_card(player, dragon);
		modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.move_to_hand(target, {domain::Reason::RULE});
		sources.emplace_back(source);
		summoned.emplace_back(target);
	}
	// 第一只灵龙解放后,对方场上仍有怪兽,第二只灵龙也能发动
	modify.place(world.create_card(domain::Player::FIRST, dragon), domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	for (const auto source: sources)
	{
		const auto player = source.get().controller();
		execution::ChainLink link{player, domain::EffectSpeed::QUICK, source, effect, {player, source}};
		REQUIRE(executor.can_activate(activated, link.context()).feasible());
		REQUIRE(executor.commit_link(chain, std::move(link)).feasible());
	}
	REQUIRE(executor.resolve(chain).has_value());
	const auto windows = chain.collect_event_windows();
	REQUIRE(windows.size() == 6);
	for (const auto index: {0uz, 1uz})
	{
		const auto& release = windows[index * 2];
		const auto& sent = windows[index * 2 + 1];
		CHECK(release.source == dsl::TriggerSource{domain::EventCode::RELEASED});
		CHECK(sent.source == dsl::TriggerSource{domain::EventCode::SENT_TO_GRAVEYARD});
		CHECK(release.payload.sole_card() == &sources[index].get());
		CHECK(sent.payload.sole_card() == &sources[index].get());
		CHECK(release.chain_link == index + 1);
		CHECK(sent.chain_link == index + 1);
		CHECK_FALSE(release.current);
		CHECK_FALSE(sent.current);
		CHECK_FALSE(release.same_batch);
		CHECK(sent.same_batch);
		const auto& success = windows[5 - index];
		CHECK(success.source == dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS});
		CHECK(success.payload.sole_card() == &summoned[index].get());
		CHECK(success.chain_link == index + 1);
		CHECK(success.current == (index == 0));
	}
}

TEST_CASE("execution::Formula 原来源失去控制、离场或同一实例再出场均不能继续旧手续")
{
	constexpr domain::CardCode formula{50091196}, skull{70781052}, star{44508094};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{formula, skull, star}).value();
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, cards};
	auto& tuner = world.create_card(player, formula);
	auto& other = world.create_card(player, skull);
	auto& target = world.create_card(player, star);
	const domain::MonsterPlacement place{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
	modify.place(tuner, place);
	modify.place(other, domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK});
	modify.move_to_extra_deck(target, {domain::Reason::RULE});
	const execution::SynchroSummonRules rules{world, cards, executor.state_resolver(), executor.interpreter()};
	const state::CardRelation source{tuner};
	REQUIRE(rules.has_available_target(player, source));
	SUBCASE("效果选额外不能默认取多手续中的一条")
	{
		const auto script = read_inline_script(
			star,
			R"({
			"identity":{"monster":{"tags":["SYNCHRO"],"attribute":"WIND","race":"DRAGON","level":8,"attack":2500,"defense":2000}},
			"summons":[{"method":"synchro","tuner":true,"non_tuner":true},{"method":"synchro","tuner":true,"non_tuner":true,"max_non_tuners":1}]
		})"
		);
		REQUIRE(script);
		const auto route = execution::SynchroSummonRules::effect_route(*script);
		REQUIRE_FALSE(route);
		CHECK(route.error().contains("multiple"));
		return;
	}
	SUBCASE("转移控制")
	{
		modify.move_to_monster(tuner, domain::Player::SECOND, {domain::Reason::EFFECT}, place);
		CHECK(rules.available_targets(player, state::CardRelation{tuner}).empty());
	}
	SUBCASE("回额外再出场")
	{
		modify.move_to_extra_deck(tuner, {domain::Reason::EFFECT});
		CHECK(rules.available_targets(player, source).empty());
		modify.move_to_monster(tuner, player, {domain::Reason::SUMMON}, place);
		CHECK(rules.available_targets(player, state::CardRelation{tuner}).size() == 1);
	}
	CHECK(rules.available_targets(player, source).empty());
}

TEST_CASE("execution::Link 必选来源失去控制或同一实例离场再出场均不能继续旧手续")
{
	constexpr domain::CardCode ip{65741786}, ufo{7602840}, decode{1861629};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{ip, ufo, decode}).value();
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, cards};
	auto& required = world.create_card(player, ip);
	auto& other = world.create_card(player, ufo);
	auto& target = world.create_card(player, decode);
	const domain::MonsterPlacement place{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK};
	modify.place(required, place);
	modify.place(other, domain::MonsterPlacement{domain::FieldColumn::C2, domain::Position::FACE_UP_ATTACK});
	modify.move_to_extra_deck(target, {domain::Reason::RULE});
	const execution::LinkSummonRules rules{world, cards, executor.state_resolver(), executor.interpreter()};
	const state::CardRelation source{required};
	const auto targets = rules.available_targets(player, source);
	REQUIRE(targets.size() == 1);
	SUBCASE("转移控制")
	{
		modify.move_to_monster(required, domain::Player::SECOND, {domain::Reason::EFFECT}, place);
		CHECK_FALSE(rules.has_available_target(player, state::CardRelation{required}));
	}
	SUBCASE("回额外再出场")
	{
		modify.move_to_extra_deck(required, {domain::Reason::EFFECT});
		CHECK_FALSE(rules.has_available_target(player, source));
		modify.move_to_monster(required, player, {domain::Reason::SUMMON}, place);
		CHECK(rules.has_available_target(player, state::CardRelation{required}));
	}
	CHECK_FALSE(rules.has_available_target(player, source));
	CHECK_FALSE(rules.build_material_selection(player, targets.front(), source));
}
