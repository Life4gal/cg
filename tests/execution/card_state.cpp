#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

TEST_CASE("execution::CardStateResolver 叠加静态修饰并保留印刷值")
{
	const TempDirectory directory{"cg-interp-static"};
	constexpr domain::CardCode target_code{70200010};
	constexpr domain::CardCode source_code{70200011};

	write_script(
		directory.path(),
		"70200010.json",
		R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}})"
	);
	write_script(
		directory.path(),
		"70200011.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":0,"defense":0}},"effects":[{"type":"static","apply_to":{"call":"is_code","args":{"card":{"call":"$"},"code":70200010}},"modifiers":[{"call":"add_numeric_property","args":{"property":"ATTACK","value":500}},{"call":"change_level","args":{"delta":1}},{"call":"add_attribute","args":{"attribute":"WIND"}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	const auto built = environment.library.build(std::array{target_code, source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& target = world.create_card(domain::Player::FIRST, target_code);

	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(target, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const auto& resolver = executor.state_resolver();

	// 当前值 = 原本值 + 静态修饰
	CHECK(resolver.attack(target) == 1500);
	CHECK(resolver.level(target) == 5);
	CHECK(resolver.contains_attribute(target, domain::Attribute::WIND));
	CHECK(resolver.contains_attribute(target, domain::Attribute::EARTH));

	// 原本值不受修饰影响
	CHECK(resolver.origin_attack(target) == 1000);
	CHECK(resolver.origin_level(target) == 4);
	CHECK_FALSE(resolver.origin_is_attribute(target, domain::Attribute::WIND));
	CHECK(resolver.origin_is_attribute(target, domain::Attribute::EARTH));

	// 印刷原型仍然可见
	CHECK(resolver.origin_kind(target) == domain::CardType::MONSTER);
	CHECK(resolver.contains_card_types(target, {domain::CardType::MONSTER}));
	CHECK_FALSE(resolver.contains_card_types(target, {domain::CardType::SPELL}));
	// 多个类型按"任一命中"
	CHECK(resolver.contains_card_types(target, {domain::CardType::SPELL, domain::CardType::MONSTER}));

	// 两局共享同一份静态效果定义。apply_to 内的 is_code 会再次查询有效属性。
	state::State other_world{};
	state::Modify other_modify{other_world};
	TestSelector other_selector{};
	std::mt19937_64 other_random{1234};
	execution::EffectExecutor other{other_world, other_random, other_selector.decisions, *built};
	REQUIRE(other.card_set().find_script(source_code) == executor.card_set().find_script(source_code));
	auto& other_source = other_world.create_card(domain::Player::FIRST, source_code);
	auto& other_target = other_world.create_card(domain::Player::FIRST, target_code);
	other_modify.move_to_hand(other_source, {domain::Reason::RULE});
	other_modify.place(other_target, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	const auto& other_resolver = other.state_resolver();
	CHECK(other_resolver.attack(other_target) == 1000);
	CHECK(resolver.attack(target) == 1500);
	modify.move_to_hand(source, {domain::Reason::EFFECT});
	other_modify.place(other_source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	CHECK(other_resolver.attack(other_target) == 1500);
	CHECK(other_resolver.origin_attack(other_target) == 1000);
	CHECK(resolver.attack(target) == 1000);
}

TEST_CASE("execution::ENV 两份脚本声明同一玩家状态,只在当前对局生效")
{
	const TempDirectory directory{"cg-env-player-state"};
	write_script(directory.path(),
	             "6204.json",
	             R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"states":{"player_guard":{"scope":"PLAYER","lifetime":"UNTIL_END_OF_TURN"}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},
			"condition":{"eq":[{"call":"player_state","args":{"player":"SELF","key":"player_guard"}},1]},"effect":[]}]
	})");
	constexpr domain::CardCode writer{70300061};
	constexpr domain::CardCode reader{6204};
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{writer, reader});
	REQUIRE(cards.has_value());
	const auto* setter = first_activated(*cards->find_script(writer));
	const auto* check = first_activated(*cards->find_script(reader));
	REQUIRE(setter != nullptr);
	REQUIRE(check != nullptr);
	constexpr auto player = domain::Player::FIRST;
	for (const auto write: {true, false})
	{
		state::State world{};
		TestSelector selector{};
		std::mt19937_64 random{1234};
		execution::EffectExecutor executor{world, random, selector.decisions, *cards};
		if (write)
		{
			execution::Context context{player, world.create_card(player, writer)};
			REQUIRE(executor.execute(*setter, context).has_value());
		}
		execution::Context context{player, world.create_card(player, reader)};
		const auto result = executor.interpreter().evaluate(*check->condition, context);
		REQUIRE(result.has_value());
		CHECK(static_cast<bool>(std::get<execution::Boolean>(*result)) == write);
	}
}

TEST_CASE("execution::ENV 卡片库释放后卡集仍借用原词汇表并能读写状态")
{
	constexpr domain::CardCode code{70300061};
	const content::Vocabulary vocabulary{};
	const auto cards = [&]
	{
		content::CardLibrary library{vocabulary};
		for (const auto& root: library.roots())
		{
			library.remove_root(root);
		}
		library.add_root(CG_TEST_CARDS_DIR);
		return library.build(std::array{code});
	}();
	REQUIRE(cards.has_value());
	REQUIRE(&cards->vocabulary() == &vocabulary);
	const auto* script = cards->find_script(code);
	REQUIRE(script != nullptr);
	const auto* setter = first_activated(*script);
	REQUIRE(setter != nullptr);

	constexpr auto player = domain::Player::FIRST;
	state::State world{};
	TestSelector selector{};
	std::mt19937_64 random{1234};
	execution::EffectExecutor executor{world, random, selector.decisions, *cards};
	execution::Context context{player, world.create_card(player, code)};
	REQUIRE(executor.execute(*setter, context).has_value());
	CHECK(state::Query{world}.player_state(player, dsl::StateKey::of("player_guard")) == 1);
}

TEST_CASE("execution::ENV 另一线程复用缓存脚本并按本局声明写入状态")
{
	constexpr domain::CardCode owner{70300061};
	constexpr domain::CardCode other{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto first = environment.library.build(std::array{owner});
	REQUIRE(first.has_value());
	auto success = false;
	std::jthread worker{[&]
	{
		const auto cards = environment.library.build(std::array{other, owner});
		if (!cards || cards->find_script(owner) != first->find_script(owner))
		{
			return;
		}
		const auto* setter = first_activated(*cards->find_script(owner));
		if (!setter)
		{
			return;
		}
		state::State world{};
		TestSelector selector{};
		std::mt19937_64 random{1234};
		execution::EffectExecutor executor{world, random, selector.decisions, *cards};
		constexpr auto player = domain::Player::FIRST;
		execution::Context context{player, world.create_card(player, owner)};
		const state::Query query{world};
		success = executor.execute(*setter, context).has_value() && query.player_state(player, dsl::StateKey::of("player_guard")) == 1;
	}};
	worker.join();
	CHECK(success);
	CHECK(first->states().declaration_of(dsl::StateKey::of("guard_active")) == nullptr);
}

TEST_CASE("execution::EffectExecutor 脚本私有状态:写入可读,按寿命清点")
{
	constexpr domain::CardCode source_code{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& other = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_deck_top(other, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 2);

	const auto* setter = std::get_if<dsl::ActivatedEffect>(&script->effects[0].body);
	const auto* reader = std::get_if<dsl::ActivatedEffect>(&script->effects[1].body);
	REQUIRE(setter != nullptr);
	REQUIRE(reader != nullptr);

	const auto guard_key = dsl::StateKey::of("guard_active");
	const auto marked_key = dsl::StateKey::of("marked_card");
	REQUIRE(guard_key.valid());
	REQUIRE(marked_key.valid());

	execution::Context context{domain::Player::FIRST, source};

	// 还没写:读 0、没有键、条件不成立
	CHECK(query.state(source, guard_key) == 0);
	CHECK_FALSE(query.has_state(source, marked_key));
	CHECK_FALSE(executor.can_activate(*reader, context).feasible());

	// 写入(干跑不落地)
	REQUIRE(executor.activate(*reader, context) == false);
	CHECK_FALSE(query.has_state(source, guard_key));

	REQUIRE(executor.execute(*setter, context));
	CHECK(query.state(source, guard_key) == 1);
	CHECK(query.has_state(source, marked_key));

	// "这个标记是关于哪张卡的":比实例身份,不是比卡密
	CHECK(query.state_card(source, marked_key, source));
	CHECK_FALSE(query.state_card(source, marked_key, other));

	// 条件现在成立
	CHECK(executor.can_activate(*reader, context).feasible());

	// 指纹覆盖状态
	const auto before = world.hash();
	modify.set_state(source, guard_key, dsl::StateLifetime::UNTIL_END_OF_TURN, 2);
	CHECK(world.hash() != before);

	// 回合结束:UNTIL_END_OF_TURN 消失,STANDARD 还在
	modify.clear_turn_flags();
	CHECK_FALSE(query.has_state(source, guard_key));
	CHECK(query.has_state(source, marked_key));

	// 离场:STANDARD 消失
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	CHECK_FALSE(query.has_state(source, marked_key));
}

TEST_CASE("state::Modify FACE_UP_ONLY 状态只在离场或翻里侧时失效")
{
	constexpr domain::CardCode source_code{70300060};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};

	auto& card = world.create_card(domain::Player::FIRST, source_code);
	modify.place(card, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	const auto key = dsl::StateKey::of("marked_card");
	REQUIRE(key.valid());

	modify.set_state(card, key, dsl::StateLifetime::FACE_UP_ONLY, 1);
	REQUIRE(query.has_state(card, key));

	// 表侧 -> 表侧(攻/守变更):不该失效
	modify.change_position(card, domain::Position::FACE_UP_DEFENSE);
	CHECK(query.has_state(card, key));

	// 表侧 -> 里侧:失效
	modify.change_position(card, domain::Position::FACE_DOWN_DEFENSE);
	CHECK_FALSE(query.has_state(card, key));

	// 再写上,离场:失效
	modify.set_state(card, key, dsl::StateLifetime::FACE_UP_ONLY, 1);
	REQUIRE(query.has_state(card, key));
	modify.move_to_graveyard(card, {domain::Reason::RULE});
	CHECK_FALSE(query.has_state(card, key));
}

TEST_CASE("execution::EffectExecutor 玩家级脚本状态:写入可读,回合结束清除")
{
	constexpr domain::CardCode source_code{70300061};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 2);

	const auto* setter = std::get_if<dsl::ActivatedEffect>(&script->effects[0].body);
	const auto* reader = std::get_if<dsl::ActivatedEffect>(&script->effects[1].body);
	REQUIRE(setter != nullptr);
	REQUIRE(reader != nullptr);

	const auto key = dsl::StateKey::of("player_guard");
	REQUIRE(key.valid());
	REQUIRE(executor.card_set().states().declaration_of(key)->scope == dsl::StateScope::PLAYER);

	execution::Context context{domain::Player::FIRST, source};

	CHECK(query.player_state(domain::Player::FIRST, key) == 0);
	CHECK_FALSE(query.has_player_state(domain::Player::FIRST, key));
	CHECK_FALSE(executor.can_activate(*reader, context).feasible());

	REQUIRE(executor.execute(*setter, context));
	CHECK(query.player_state(domain::Player::FIRST, key) == 1);
	CHECK(query.has_player_state(domain::Player::FIRST, key));
	CHECK(executor.can_activate(*reader, context).feasible());

	// 玩家级状态挂在玩家身上,不挂在卡上
	CHECK_FALSE(query.has_state(source, key));

	// 指纹覆盖玩家级状态
	const auto before = world.hash();
	modify.set_player_state(domain::Player::FIRST, key, dsl::StateLifetime::UNTIL_END_OF_TURN, 2);
	CHECK(world.hash() != before);

	// 回合结束:UNTIL_END_OF_TURN 清除
	modify.clear_turn_flags();
	CHECK_FALSE(query.has_player_state(domain::Player::FIRST, key));

	// 手动清除
	modify.set_player_state(domain::Player::SECOND, key, dsl::StateLifetime::MANUAL, 3);
	CHECK(query.player_state(domain::Player::SECOND, key) == 3);
	modify.clear_player_state(domain::Player::SECOND, key);
	CHECK_FALSE(query.has_player_state(domain::Player::SECOND, key));
}

TEST_CASE("execution::EffectExecutor 持续修饰:到期/离场后失效")
{
	constexpr domain::CardCode source_code{70300062};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(script->effects.size() == 1);

	const auto* effect = std::get_if<dsl::ActivatedEffect>(&script->effects.front().body);
	REQUIRE(effect != nullptr);

	const auto& resolver = executor.state_resolver();
	CHECK(resolver.attack(source) == 1000);

	// 授予:攻击力 +1000,直到回合结束
	execution::Context context{domain::Player::FIRST, source};
	REQUIRE(executor.execute(*effect, context));
	CHECK(query.lingering_modifiers().size() == 1);
	CHECK(resolver.attack(source) == 2000);

	// 回合结束:持续修饰失效
	const auto hash_with_modifier = world.hash();
	modify.clear_turn_flags();
	CHECK(query.lingering_modifiers().empty());
	CHECK(resolver.attack(source) == 1000);
	CHECK(world.hash() != hash_with_modifier);

	// 再授予一次,离场:失效
	REQUIRE(executor.execute(*effect, context));
	CHECK(resolver.attack(source) == 2000);
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	CHECK(query.lingering_modifiers().empty());
}

TEST_CASE("execution::Link 无等级和守备力,超量只有阶级,占位效果不提供修饰")
{
	constexpr domain::CardCode decode{1861629}, nova{58069384}, ufo{7602840};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, nova, ufo}).value();
	state::State world{};
	TestSelector selector{};
	std::mt19937_64 random{1234};
	execution::EffectExecutor executor{world, random, selector.decisions, cards};
	const auto& resolver = executor.state_resolver();
	const auto& link = world.create_card(domain::Player::FIRST, decode);
	const auto& xyz = world.create_card(domain::Player::FIRST, nova);
	const auto& machine = world.create_card(domain::Player::FIRST, ufo);
	CHECK_FALSE(resolver.origin_level(link));
	CHECK_FALSE(resolver.level(link));
	CHECK_FALSE(resolver.origin_rank(link));
	CHECK_FALSE(resolver.origin_defense(link));
	CHECK_FALSE(resolver.defense(link));
	CHECK_FALSE(resolver.origin_is_defense(link, 0));
	CHECK(resolver.attack(link) == 2300);
	CHECK(resolver.origin_link_marker(link).size() == 3);
	CHECK_FALSE(resolver.level(xyz));
	CHECK_FALSE(resolver.origin_level(xyz));
	CHECK(resolver.origin_rank(xyz) == 5);
	CHECK(resolver.defense(xyz) == 1600);
	CHECK(resolver.level(machine) == 6);
	CHECK_FALSE(resolver.origin_rank(machine));
	CHECK(resolver.contains_card_subtype(machine, domain::CardSubtype::EFFECT));
	CHECK_FALSE(resolver.contains_card_subtype(machine, domain::CardSubtype::NORMAL));
}

TEST_CASE("execution::Link 混合加成、存在性短路和群体改变表示只作用于适用卡")
{
	const TempDirectory directory{"cg-link-properties"};
	constexpr domain::CardCode decode{1861629}, source{70200030};
	write_script(
		directory.path(),
		"70200030.json",
		R"({
			"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":4,"attack":0,"defense":0}},
			"effects":[
				{"type":"static","apply_to":true,"modifiers":[
					{"call":"add_numeric_property","args":{"property":"ATTACK","value":500}},
					{"call":"add_numeric_property","args":{"property":"DEFENSE","value":500}},
					{"call":"change_level","args":{"delta":1}}
				]},
				{"type":"static","apply_to":{"and":[
					{"call":"has_level","args":{"card":{"call":"$"}}},
					{"call":"origin_has_level","args":{"card":{"call":"$"}}},
					{"call":"has_defense","args":{"card":{"call":"$"}}},
					{"call":"origin_has_defense","args":{"card":{"call":"$"}}},
					{"eq":[{"call":"origin_defense","args":{"card":{"call":"$"}}},0]}
				]},"modifiers":[{"call":"add_numeric_property","args":{"property":"ATTACK","value":100}}]},
				{"type":"activated","activation":{"mode":"ignition"},"effect":[
					{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["MONSTER","EXTRA_MONSTER"]}},"as":"target","do":[
						{"call":"change_position","args":{"card":{"var":"target"},"position":"FACE_UP_DEFENSE"}}
					]}
				]}
			]
		})"
	);
	const TestEnvironment environment{std::array{directory.path(), std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{decode, source});
	REQUIRE_MESSAGE(cards, (cards ? "" : cards.error().front()));
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};
	execution::EffectExecutor executor{world, random, selector.decisions, *cards};
	constexpr auto first = domain::Player::FIRST;
	auto& normal = world.create_card(first, source);
	auto& link = world.create_card(first, decode);
	modify.place(normal, domain::MonsterPlacement{domain::FieldColumn::C1, domain::Position::FACE_UP_ATTACK});
	modify.place(link, domain::ExtraMonsterPlacement{domain::FieldColumn::EX1, domain::Position::FACE_UP_ATTACK});
	const auto& resolver = executor.state_resolver();
	CHECK(resolver.origin_is_defense(normal, 0));
	CHECK(resolver.defense(normal) == 500);
	CHECK(resolver.attack(normal) == 600);
	CHECK(resolver.level(normal) == 5);
	CHECK(resolver.attack(link) == 2800);
	CHECK_FALSE(resolver.defense(link));
	CHECK_FALSE(resolver.level(link));
	execution::Context context{first, normal};
	const auto& effect = std::get<dsl::ActivatedEffect>(cards->find_effect({source, 2})->body);
	REQUIRE(executor.execute(effect, context));
	CHECK(domain::is_face_up_attack(link.placement()));
	CHECK(domain::position_of(normal.placement()) == domain::Position::FACE_UP_DEFENSE);
	REQUIRE(context.pending_events.size() == 1);
	CHECK(context.pending_events.front().code == domain::EventCode::POSITION_CHANGED);
	CHECK(context.pending_events.front().payload.sole_card() == &normal);
}
