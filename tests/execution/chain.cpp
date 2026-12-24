#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

TEST_CASE("execution::EffectExecutor 按 SEGOC 顺序收集触发并结算连锁")
{
	const TempDirectory directory{"cg-interp-segoc"};
	constexpr domain::CardCode mandatory_turn_player{70200001};
	constexpr domain::CardCode mandatory_opponent{70200002};
	constexpr domain::CardCode optional_turn_player{70200003};

	write_script(directory.path(), "70200001.json", trigger_monster(R"({"call": "draw", "args": {"players": ["SELF"], "count": 1}})", false));
	write_script(directory.path(), "70200002.json", trigger_monster(R"({"call": "effect_damage", "args": {"players": ["SELF"], "amount": 100}})", false));
	write_script(directory.path(), "70200003.json", trigger_monster(R"({"call": "recover_life", "args": {"players": ["SELF"], "amount": 100}})", true));

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(
		std::array{mandatory_turn_player, mandatory_opponent, optional_turn_player}
	);
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& a = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	auto& b = world.create_card(domain::Player::SECOND, mandatory_opponent);
	auto& c = world.create_card(domain::Player::FIRST, optional_turn_player);

	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 8000);

	auto& deck_card = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	auto& deck_card_2 = world.create_card(domain::Player::FIRST, mandatory_turn_player);
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});
	modify.move_to_deck_top(deck_card_2, {domain::Reason::RULE});

	modify.place(a, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(b, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(c, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const execution::EventWindow window{domain::EventCode::SPECIAL_SUMMON_SUCCESS};
	SUBCASE("第一位玩家回合,按收集顺序建链")
	{
		const auto triggered = executor.collect_triggered(std::span{&window, 1}, domain::Player::FIRST);

		REQUIRE(triggered.size() == 3);
		// SEGOC:必发优先;同组内回合玩家优先
		CHECK(triggered[0].instance.card().get().code() == mandatory_turn_player);
		CHECK(triggered[1].instance.card().get().code() == mandatory_opponent);
		CHECK(triggered[2].instance.card().get().code() == optional_turn_player);

		execution::Chain chain{};
		REQUIRE(executor.build_chain(chain, triggered).has_value());
		REQUIRE(chain.size() == 3);
		CHECK(&chain[0].source().get() == &a);
		CHECK(&chain[1].source().get() == &b);
		CHECK(&chain[2].source().get() == &c);

		// 逆序结算:每个效果都生效
		CHECK(executor.resolve(chain));
		CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
		CHECK(query.life_points(domain::Player::SECOND) == 7900);
		CHECK(query.life_points(domain::Player::FIRST) == 8100);
	}
	SUBCASE("第二位玩家回合,四组齐全且同组保持收集顺序")
	{
		auto& turn_optional = world.create_card(domain::Player::SECOND, optional_turn_player);
		auto& another = world.create_card(domain::Player::FIRST, optional_turn_player);
		modify.place(turn_optional, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
		modify.place(another, domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK});

		const auto ordered = executor.collect_triggered(window, domain::Player::SECOND);
		REQUIRE(ordered.size() == 5);
		CHECK(ordered[0].instance.card() == b);
		CHECK(ordered[1].instance.card() == a);
		CHECK(ordered[2].instance.card() == turn_optional);
		CHECK(ordered[3].instance.card() == c);
		CHECK(ordered[4].instance.card() == another);
	}
}

TEST_CASE("execution::EffectExecutor 收集翻转触发")
{
	const TempDirectory directory{"cg-interp-flip"};
	constexpr domain::CardCode flip_code{70200040};
	constexpr domain::CardCode filler_code{70200041};

	write_script(
		directory.path(),
		"70200040.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"EARTH","race":"ROCK","level":3,"attack":800,"defense":1200}},"effects":[{"type":"activated","activation":{"mode":"trigger","source":[{"event":"FLIP"}],"optional":true},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);
	write_script(
		directory.path(),
		"70200041.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(std::array{flip_code, filler_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& flip = world.create_card(domain::Player::FIRST, flip_code);
	auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

	modify.place(flip, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_DEFENSE});
	modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const execution::EventWindow window{dsl::TriggerSource{domain::EventCode::FLIP}, flip};
	const auto triggered = executor.collect_triggered(std::span{&window, 1}, domain::Player::FIRST);

	REQUIRE(triggered.size() == 1);
	CHECK(triggered.front().instance.card().get().code() == flip_code);

	execution::Chain chain{};
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	CHECK(executor.resolve(chain));
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND) == 1);
}

TEST_CASE("execution::EffectExecutor B1 发动与结算按本环位置判断直接连锁")
{
	constexpr domain::CardCode protected_spell{70500052};
	constexpr domain::CardCode negator{70500053};
	constexpr domain::CardCode watcher{70500034};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{protected_spell, negator, watcher});
	REQUIRE(cards.has_value());
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& monster = world.create_card(second, negator);

	// 诱发效果在顺序确定后按实际入链顺序读取上一环
	{
		state::Modify modify{world};
		auto& source = world.create_card(first, watcher);
		constexpr domain::MonsterPlacement placement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
		modify.place(source, placement);
		modify.place(monster, placement);
		const execution::EventWindow window{domain::EventCode::EFFECT_DAMAGE, source, second, 100};
		const auto triggered = executor.collect_triggered(window, first);
		REQUIRE(triggered.size() == 2);
		execution::Chain chain{};
		REQUIRE(executor.build_chain(chain, triggered).has_value());
		REQUIRE(chain.size() == 2);
		CHECK(&chain.front().source().get() == &source);
		CHECK(&chain.back().source().get() == &monster);
		// 诱发链离开 build_chain 时不能携带指向局部容器的游标
		CHECK_FALSE(chain.back().context().has_chain());
		auto resolving = std::move(chain);
		resolving.build();
		CHECK(resolving.front().context().has_chain());
		CHECK_FALSE(resolving.front().context().has_linked_chain());
		CHECK(resolving.front().context().previous_link() == nullptr);
		CHECK(resolving.back().context().has_linked_chain());
		CHECK(resolving.back().context().previous_link() == &resolving.front());
	}

	auto& spell = world.create_card(first, protected_spell);
	execution::Chain chain{};
	chain.emplace_back(first, domain::EffectSpeed::NORMAL, spell, dsl::EffectRef{.code = protected_spell, .index = 0}, execution::Context{first, spell});
	const dsl::Expression exists{dsl::PrimitiveCall{.primitive = dsl::Primitive::CHAIN_EXISTS, .args = {}}};
	const dsl::Expression activation{dsl::PrimitiveCall{.primitive = dsl::Primitive::CHAIN_IS_CARD_ACTIVATION, .args = {}}};
	const auto check = [&](execution::Context& context, const bool has_previous, const bool card_activation) -> void
	{
		const auto previous = executor.interpreter().evaluate(exists, context);
		const auto is_card = executor.interpreter().evaluate(activation, context);
		REQUIRE(previous.has_value());
		REQUIRE(is_card.has_value());
		CHECK(std::get<execution::Boolean>(*previous) == execution::Boolean{has_previous});
		CHECK(std::get<execution::Boolean>(*is_card) == execution::Boolean{card_activation});
	};

	execution::Context response{second, monster, execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()}};
	check(response, true, true);
	constexpr dsl::EffectRef negate{.code = negator, .index = 0};
	chain.emplace_back(second, domain::EffectSpeed::QUICK, monster, negate, std::move(response));

	SUBCASE("发动保护不妨碍无效效果")
	{
		REQUIRE(executor.resolve(chain).has_value());
		CHECK_FALSE(chain.front().activation_negated());
		CHECK(chain.front().effect_negated());
	}
	SUBCASE("第三环不能越过怪兽效果响应第一环的魔法卡发动")
	{
		auto& other = world.create_card(first, negator);
		execution::Context third{first, other, execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()}};
		check(third, true, false);
		chain.emplace_back(first, domain::EffectSpeed::QUICK, other, negate, std::move(third));
		REQUIRE(executor.resolve(chain).has_value());
		check(chain[0].context(), false, false);
		check(chain[1].context(), true, true);
		check(chain[2].context(), true, false);
		CHECK_FALSE(chain[0].effect_negated());
		CHECK(chain[1].effect_negated());
	}
}

TEST_CASE("execution::Chain B1 四环连锁按发动者筛选并无效多个前置环")
{
	// 直接验证执行层的游标与下标操作,不依赖脚本前端。以时空转生筛选对方链环为例
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode code{70500053};
	constexpr dsl::EffectRef effect{.code = code, .index = 0};
	state::State world{};
	execution::Chain chain{};
	const auto append = [&](const domain::Player controller) -> void
	{
		auto& card = world.create_card(controller, code);
		chain.emplace_back(controller, domain::EffectSpeed::QUICK, card, effect, execution::Context{controller, card});
	};
	append(first);
	append(second);
	append(first);
	append(second);
	chain.build();
	const auto& context = chain.back().context();
	REQUIRE(context.previous_link() == &chain[2]);
	REQUIRE(context.previous_link(1) == &chain[1]);
	REQUIRE(context.previous_link(2) == &chain[0]);
	CHECK(context.previous_link(3) == nullptr);
	for (std::size_t offset = 0; auto* link = context.previous_link(offset); ++offset)
	{
		if (link->controller() != context.controller)
		{
			link->negate_activation();
		}
	}

	CHECK(chain[0].activation_negated());
	CHECK_FALSE(chain[1].activation_negated());
	CHECK(chain[2].activation_negated());
	CHECK_FALSE(chain[3].activation_negated());
}

TEST_CASE("execution::EffectExecutor B1 本次无效成功后才尝试破坏仍关联的来源卡")
{
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode monster{70500002};
	constexpr domain::CardCode counter{70500012};
	constexpr domain::CardCode activation_protected{70500052};
	constexpr domain::CardCode negator{70500055};
	constexpr domain::CardCode effect_protected{70500054};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster, counter, activation_protected, negator, effect_protected});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	execution::Chain chain{};
	constexpr domain::MonsterPlacement placement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	constexpr domain::FieldSpellPlacement field{.position = domain::Position::FACE_UP_ATTACK};
	const auto start = [&](const domain::CardCode code) -> state::CardInstance&
	{
		auto& source = world.create_card(first, code);
		modify.place(source, code == monster ? domain::Placement{placement} : domain::Placement{field});
		chain.emplace_back(first, domain::EffectSpeed::NORMAL, source, dsl::EffectRef{.code = code, .index = 0}, execution::Context{first, source});
		return source;
	};
	const auto respond = [&](const dsl::EffectRef effect) -> void
	{
		auto& card = world.create_card(second, effect.code);
		const auto speed = effect.code == counter ? domain::EffectSpeed::COUNTER : domain::EffectSpeed::QUICK;
		chain.emplace_back(second, speed, card, effect, execution::Context{second, card});
		chain.build();
		REQUIRE(executor.resolve_link(chain.back()).has_value());
	};
	constexpr dsl::EffectRef disable{.code = negator, .index = 0};
	constexpr dsl::EffectRef negate{.code = counter, .index = 0};
	const auto events = [&]() -> const execution::PendingEventList&
	{
		return chain.back().context().pending_events;
	};

	SUBCASE("发动保护不妨碍无效效果并破坏")
	{
		const auto& source = start(activation_protected);
		respond(disable);
		CHECK_FALSE(chain.front().activation_negated());
		CHECK(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		CHECK(source.move_provenance().reason.contains(domain::Reason::EFFECT));
		CHECK(source.move_provenance().reason.contains(domain::Reason::DESTROY));
		REQUIRE(events().size() == 3);
		CHECK(events()[0].code == domain::EventCode::DESTROYED);
		CHECK(events()[1].code == domain::EventCode::EFFECT_DESTROYED);
		CHECK(events()[2].code == domain::EventCode::SENT_TO_GRAVEYARD);
		for (const auto& event: events())
		{
			CHECK(event.payload.sole_card() == &source);
		}
	}
	SUBCASE("效果保护阻止无效效果和后续破坏")
	{
		const auto& source = start(effect_protected);
		respond(disable);
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::FIELD_SPELL);
		CHECK(events().empty());
		REQUIRE(executor.resolve_link(chain.front()).has_value());
		REQUIRE(chain.front().context().pending_events.size() == 1);
		CHECK(chain.front().context().pending_events.front().code == domain::EventCode::RECOVERED);
	}
	SUBCASE("效果保护不妨碍无效发动")
	{
		const auto& source = start(effect_protected);
		respond(negate);
		CHECK(chain.front().activation_negated());
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
		REQUIRE(events().size() == 3);
		CHECK(events().back().code == domain::EventCode::SENT_TO_GRAVEYARD);
	}
	SUBCASE("已被无效的发动不再次破坏")
	{
		const auto& source = start(monster);
		chain.front().negate_activation();
		respond(negate);
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("已被无效的效果不再次破坏")
	{
		const auto& source = start(monster);
		chain.front().negate_effect();
		respond(disable);
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("有破坏抗性时仅无效效果")
	{
		const auto& source = start(monster);
		modify.place(world.create_card(first, effect_protected), field);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("组破坏按原因检查抗性,重复引用只处理一次")
	{
		const auto& source = start(monster);
		auto& spell = world.create_card(first, effect_protected);
		modify.place(spell, field);
		execution::Context context{second, world.create_card(second, negator)};
		constexpr dsl::BindingId targets{0};
		auto reason = domain::Reason::EFFECT;
		SUBCASE("同时破坏时先检查整组抗性,即使提供抗性的卡排在前面") {}
		SUBCASE("效果破坏的细分原因也不能绕过抗性")
		{
			reason = domain::Reason::DESTROY;
		}
		SUBCASE("战斗破坏不受效果破坏抗性影响")
		{
			reason = domain::Reason::BATTLE;
		}
		SUBCASE("战斗破坏的细分原因也记录战斗事件")
		{
			reason = domain::Reason::BATTLE_DESTROY;
		}
		const auto battle = reason == domain::Reason::BATTLE || reason == domain::Reason::BATTLE_DESTROY;
		context.frame.bindings.emplace(targets, execution::Group{state::reference_slots_type{battle ? source : spell, source}});
		dsl::ExpressionList args{};
		args.push_back(dsl::Expression{dsl::BindingRef{.id = targets}});
		args.push_back(dsl::Expression{dsl::Literal{.value = static_cast<dsl::Literal::number_type>(reason)}});
		const dsl::Expression action{dsl::PrimitiveCall{.primitive = dsl::Primitive::DESTROY, .args = std::move(args)}};
		REQUIRE(executor.interpreter().evaluate(action, context).has_value());
		REQUIRE(context.pending_events.size() == 3);
		CHECK(context.pending_events.back().code == domain::EventCode::SENT_TO_GRAVEYARD);
		if (battle)
		{
			CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
			const auto& causes = source.move_provenance().reason;
			CHECK(causes.contains(domain::Reason::BATTLE));
			CHECK(causes.contains(domain::Reason::BATTLE_DESTROY));
			CHECK_FALSE(causes.contains(domain::Reason::DESTROY));
			CHECK(context.pending_events[0].code == domain::EventCode::BATTLE_DESTROYED);
			CHECK(context.pending_events[1].code == domain::EventCode::DESTROYED);
		}
		else
		{
			CHECK(state::zone_of(spell) == domain::Zone::GRAVEYARD);
			CHECK(state::is_monster_zone(source));
			CHECK(context.pending_events[1].code == domain::EventCode::EFFECT_DESTROYED);
		}
	}
	SUBCASE("离场后重新入场的同一实例不被破坏")
	{
		auto& source = start(monster);
		modify.move_to_graveyard(source, {domain::Reason::EFFECT});
		modify.place(source, placement);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(events().empty());
	}
	SUBCASE("翻成里侧仍有关联")
	{
		auto& source = start(monster);
		modify.change_position(source, domain::Position::FACE_DOWN_DEFENSE);
		respond(disable);
		CHECK(chain.front().effect_negated());
		CHECK(state::zone_of(source) == domain::Zone::GRAVEYARD);
	}
	SUBCASE("重新入场后受到的无效不影响之前发动的效果")
	{
		auto& source = start(monster);
		modify.move_to_hand(source, {domain::Reason::EFFECT});
		modify.place(source, placement);
		auto& draw = world.create_card(first, monster);
		modify.move_to_deck_top(draw, {domain::Reason::RULE});
		modify.add_lingering_modifier(
			{.source = source, .target = source, .primitive = dsl::Primitive::NEGATE_EFFECTS, .lifetime = dsl::StateLifetime::UNTIL_END_OF_TURN, .args = {}}
		);
		REQUIRE(executor.resolve(chain).has_value());
		CHECK(state::zone_of(draw) == domain::Zone::HAND);
	}
	SUBCASE("干跑不改链环或场面,无前一环时报告执行错误")
	{
		const auto& source = start(monster);
		execution::Context context{second, world.create_card(second, negator)};
		const dsl::Expression action{dsl::PrimitiveCall{.primitive = dsl::Primitive::NEGATE_EFFECT_AND_DESTROY, .args = {}}};
		CHECK_FALSE(executor.interpreter().evaluate(action, context).has_value());
		context.chain = execution::Context::ChainCursor{.chain = chain, .link_index = chain.size()};
		context.mode = execution::InvokeMode::DRY_RUN;
		CHECK(executor.interpreter().evaluate(action, context).has_value());
		CHECK_FALSE(chain.front().effect_negated());
		CHECK(state::is_monster_zone(source));
		CHECK(context.pending_events.empty());
	}
}

TEST_CASE("execution::EffectExecutor 无效化上一环")
{
	const TempDirectory directory{"cg-interp-negate"};
	constexpr domain::CardCode draw_code{70200050};
	constexpr domain::CardCode negate_activation_code{70200051};
	constexpr domain::CardCode negate_effect_code{70200052};
	constexpr domain::CardCode filler_code{70200053};

	write_script(
		directory.path(),
		"70200050.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);
	write_script(
		directory.path(),
		"70200051.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"negate_activation","args":{}}]}]})"
	);
	write_script(
		directory.path(),
		"70200052.json",
		R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"DARK","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"quick"},"effect":[{"call":"negate_effect","args":{}}]}]})"
	);
	write_script(
		directory.path(),
		"70200053.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]}]})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	const auto built = environment.library.build(
		std::array{draw_code, negate_activation_code, negate_effect_code, filler_code}
	);
	REQUIRE(built.has_value());

	const auto run = [&](const std::optional<domain::CardCode> negate_code) -> int
	{
		state::State world{};
		state::Modify modify{world};
		state::Query query{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& first = world.create_card(domain::Player::FIRST, draw_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		execution::EffectExecutor executor{world, random, selector.decisions, *built};

		execution::Chain chain{};
		chain.emplace_back(
			domain::Player::FIRST,
			domain::EffectSpeed::QUICK,
			first,
			dsl::EffectRef{.code = draw_code, .index = 0},
			execution::Context{domain::Player::FIRST, first}
		);

		if (negate_code.has_value())
		{
			auto& negator = world.create_card(domain::Player::SECOND, *negate_code);
			modify.place(negator, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

			chain.emplace_back(
				domain::Player::SECOND,
				domain::EffectSpeed::QUICK,
				negator,
				dsl::EffectRef{.code = *negate_code, .index = 0},
				execution::Context{domain::Player::SECOND, negator}
			);
		}

		CHECK(executor.resolve(chain));

		return static_cast<int>(query.count_zone_card(domain::Player::FIRST, domain::Zone::HAND));
	};

	// 对照:没有无效化时抽卡生效
	CHECK(run(std::nullopt) == 1);
	// 发动无效 / 效果无效都不产生效果
	CHECK(run(negate_activation_code) == 0);
	CHECK(run(negate_effect_code) == 0);
}

TEST_CASE("execution::EffectExecutor 按事件玩家/触发玩家选取对象")
{
	const TempDirectory directory{"cg-interp-players"};
	constexpr domain::CardCode source_code{70200060};
	constexpr domain::CardCode monster_code{70200061};

	write_script(
		directory.path(),
		"70200060.json",
		R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[{"call":"effect_damage","args":{"players":["EVENT_PLAYER"],"amount":300}}]}]})"
	);
	write_script(
		directory.path(),
		"70200061.json",
		R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}})"
	);

	const TestEnvironment environment{std::array{directory.path()}};
	auto built = environment.library.build(std::array{source_code, monster_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);

	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 8000);

	execution::EffectExecutor executor{world, random, selector.decisions, std::move(*built)};

	const auto* activated = first_activated(*executor.card_set().find_script(source_code));
	REQUIRE(activated != nullptr);

	// 事件玩家 = 事件窗口记录的玩家(SECOND)
	const execution::EventWindow window{dsl::TriggerSource{domain::EventCode::SPECIAL_SUMMON_SUCCESS}, opponent_monster, domain::Player::SECOND,};
	execution::Context context{domain::Player::FIRST, source, window};

	CHECK(executor.execute(*activated, context));
	CHECK(query.life_points(domain::Player::SECOND) == 7700);
	CHECK(query.life_points(domain::Player::FIRST) == 8000);
}

TEST_CASE("execution::EffectExecutor B4 白色灵龙解放自身后仍能被无效发动,回到原位也不再被破坏")
{
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode blue_eyes{89631139};
	constexpr domain::CardCode counter{70500012};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{spirit, blue_eyes, counter});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	constexpr domain::MonsterPlacement slot{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	auto& source = world.create_card(first, spirit);
	auto& summon = world.create_card(first, blue_eyes);
	auto& trap = world.create_card(second, counter);
	modify.place(source, slot);
	modify.place(world.create_card(second, blue_eyes), slot);
	modify.move_to_hand(summon, {domain::Reason::RULE});
	modify.place(trap, domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	constexpr dsl::EffectRef effect{.code = spirit, .index = 1};
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	const auto& activated = std::get<dsl::ActivatedEffect>(definition->body);
	execution::Chain chain{};
	execution::ChainLink link{first, domain::EffectSpeed::QUICK, source, effect, execution::Context{first, source}};
	REQUIRE(executor.can_activate(activated, link.context()).feasible());
	REQUIRE(executor.commit_link(chain, std::move(link)).feasible());
	REQUIRE(state::zone_of(source) == domain::Zone::GRAVEYARD);
	CHECK(source.move_provenance().reason.contains(domain::Reason::COST));
	CHECK(source.move_provenance().reason.contains(domain::Reason::RELEASE));
	chain.emplace_back(second, domain::EffectSpeed::COUNTER, trap, dsl::EffectRef{.code = counter, .index = 0}, execution::Context{second, trap});
	// 直接设置结算前的区域,只检查原链环的关联,不模拟额外的连锁手续
	SUBCASE("来源仍在墓地") {}
	SUBCASE("同一实例已回到原位")
	{
		modify.place(source, slot);
	}
	const auto zone = state::zone_of(source);
	REQUIRE(executor.resolve(chain).has_value());
	CHECK(chain.front().activation_negated());
	CHECK(chain.back().context().pending_events.empty());
	// 发动无效也不撤销解放,这两条记录仍来自第一环支付的代价
	const auto windows = chain.collect_event_windows();
	REQUIRE(windows.size() == 2);
	for (const auto& window: windows)
	{
		CHECK(window.chain_link == 1);
		CHECK_FALSE(window.current);
		CHECK(window.payload.sole_card() == &source);
	}
	CHECK(state::zone_of(source) == zone);
	CHECK(state::zone_of(summon) == domain::Zone::HAND);
}

TEST_CASE("execution::EffectExecutor 只按当前链的实例关联与效果限制发动次数")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{50091196};
	constexpr dsl::EffectRef effect{.code = code, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	const auto* definition = cards->find_effect(effect);
	REQUIRE(definition != nullptr);
	REQUIRE(definition->usage.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, code);
	auto& other = world.create_card(player, code);
	constexpr domain::MonsterPlacement placement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	modify.place(source, placement);
	modify.place(other, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});

	// 直接走支付前的最终复核,独立于方程式②的素材条件
	execution::Chain chain{};
	const auto append = [&]() noexcept
	{
		return executor.commit_link(chain, {player, domain::EffectSpeed::QUICK, source, effect, {player, source}});
	};
	REQUIRE(append().feasible());
	CHECK(append().rejected());
	CHECK(chain.size() == 1);
	CHECK(source.effect_uses().empty());
	CHECK(state::Query{world}.can_use(source, *definition));
	CHECK(chain.allows_activation(other, effect, *definition->usage));
	CHECK(chain.allows_activation(source, {.code = code, .index = 1}, *definition->usage));
	CHECK(execution::Chain{}.allows_activation(source, effect, *definition->usage));

	auto twice = *definition->usage;
	twice.count = 2;
	CHECK(chain.allows_activation(source, effect, twice));
	chain.emplace_back(player, domain::EffectSpeed::QUICK, source, effect, execution::Context{player, source});
	CHECK_FALSE(chain.allows_activation(source, effect, twice));
	modify.move_to_hand(source, {domain::Reason::EFFECT});
	modify.place(source, placement);
	CHECK(append().feasible());
	executor.finish_uses(chain, true);
	CHECK(source.effect_uses().empty());
}

TEST_CASE("execution::EffectExecutor B2 同名诱发在前一环成立后即消耗共享次数")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& first = world.create_card(player, code);
	auto& second = world.create_card(player, code);
	modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(second, domain::MonsterPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_UP_ATTACK});
	const execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, second};
	const auto triggered = executor.collect_triggered(window, player);
	REQUIRE(triggered.size() == 2);
	execution::Chain chain{};
	auto returned = false;
	SUBCASE("按顺序检查共享次数") {}
	SUBCASE("排序后第一张离场又回到原处")
	{
		returned = true;
		modify.move_to_hand(first, {domain::Reason::EFFECT});
		modify.place(first, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	}
	REQUIRE(executor.build_chain(chain, triggered).has_value());
	REQUIRE(chain.size() == 1);
	CHECK(chain.front().source() == (returned ? second : first));
	CHECK(executor.collect_triggered(window, player).empty());
}

TEST_CASE("execution::EffectExecutor B2 确认或撤回已入链的表侧次数")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, code);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	const execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, source};
	execution::Chain chain{};
	REQUIRE(executor.build_chain(chain, executor.collect_triggered(window, player)).has_value());
	REQUIRE(chain.size() == 1);
	REQUIRE(source.effect_uses().size() == 2);
	CHECK(std::ranges::count(source.effect_uses(), 1, &state::EffectUse::pending) == 1);
	auto revoked = false;
	auto failed = false;
	SUBCASE("发动无效撤回两种次数")
	{
		chain.front().negate_activation();
		revoked = true;
	}
	SUBCASE("仅效果无效保留发动次数")
	{
		chain.front().negate_effect();
	}
	SUBCASE("后环引用错误,结束待确认状态并保留已成立的次数")
	{
		chain.emplace_back(player, domain::EffectSpeed::NORMAL, source, dsl::EffectRef{.code = code, .index = 99}, execution::Context{player, source});
		failed = true;
	}
	CHECK(executor.resolve(chain).has_value() == !failed);
	for (const auto& use: source.effect_uses())
	{
		CHECK(use.pending == 0);
		CHECK(use.count == (revoked ? 0 : 1));
	}
}

TEST_CASE("execution::EffectExecutor B2 错误效果引用不能作为合法空处理")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70500058};
	state::State world{};
	auto& source = world.create_card(player, code);
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::ChainLink link{player, domain::EffectSpeed::NORMAL, source, {.code = code, .index = 99}, {player, source}};
	CHECK_FALSE(executor.resolve_link(link).has_value());
}

TEST_CASE("execution::EffectExecutor 次数用尽的诱发效果不再触发")
{
	constexpr domain::CardCode source_code{70300050};
	// 卡定义放在 tests/cards,与 flow 测试共用同一份
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	auto built = environment.library.build(std::array{source_code});
	REQUIRE(built.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	std::mt19937_64 random{1234};

	auto& source = world.create_card(domain::Player::FIRST, source_code);
	modify.move_to_graveyard(source, {domain::Reason::RULE});

	execution::EffectExecutor executor{world, random, selector.decisions, *std::move(built)};

	const auto* script = executor.card_set().find_script(source_code);
	REQUIRE(script != nullptr);
	REQUIRE(!script->effects.empty());
	const auto& effect = script->effects.front();

	const execution::EventWindow window{domain::EventCode::SENT_TO_GRAVEYARD, source};

	// 还没用过:可以触发
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).size() == 1);

	// 记一次使用后:次数已到上限,不再触发
	modify.record_use(state::CardRelation{source}, domain::Player::FIRST, effect);
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).empty());

	// 撤回后又能触发(发动被无效时回滚)
	modify.finish_use(source, domain::Player::FIRST, effect, true);
	CHECK(executor.collect_triggered(window, domain::Player::FIRST).size() == 1);
}
