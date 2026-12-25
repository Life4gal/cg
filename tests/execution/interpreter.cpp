#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::execution_tests;

TEST_CASE("execution::EffectExecutor 结算选择空组只跳过依赖选卡的分支")
{
	constexpr domain::CardCode code{70100004};
	constexpr auto player = domain::Player::FIRST;
	// 在送墓分支外追加回复,区分空组与提前结束整个效果
	const auto script = read_inline_script(
		code,
		trigger_monster(
			R"(
		{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":1,"max":1},"bind":"selected"},
		{"if":{"gt":[{"call":"group_size","args":{"group":{"var":"selected"}}},0]},"then":[
			{"call":"send_to_graveyard","args":{"cards":{"var":"selected"}}}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
			false)
	);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{player, world.create_card(player, code)};
	modify.set_life_points(player, 8000);
	SUBCASE("无候选时不询问")
	{
		REQUIRE(executor.resolve_effect(*activated, context));
		CHECK(selector.calls == 0);
		CHECK(query.count_zone_card(player, domain::Zone::GRAVEYARD) == 0);
		CHECK(query.life_points(player) == 9000);
	}
	SUBCASE("有候选时只询问一次")
	{
		auto& candidate = world.create_card(player, code);
		modify.move_to_deck_top(candidate, {domain::Reason::RULE});
		SUBCASE("必须选一张却返回空组是错误")
		{
			selector.decline_selection = true;
			CHECK_FALSE(executor.resolve_effect(*activated, context));
			CHECK(selector.calls == 1);
			CHECK(state::zone_of(candidate) == domain::Zone::DECK);
			CHECK(query.life_points(player) == 8000);
		}
		SUBCASE("选到的卡送墓")
		{
			REQUIRE(executor.resolve_effect(*activated, context));
			CHECK(selector.calls == 1);
			CHECK(state::zone_of(candidate) == domain::Zone::GRAVEYARD);
			CHECK(query.life_points(player) == 9000);
		}
	}
}

TEST_CASE("execution::EffectExecutor 空组与单张及多张的数量查询")
{
	constexpr domain::CardCode code{70100005};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":0,"max":2}},
		{"call":"recover_life","args":{"players":["SELF"],"amount":{"call":"group_size","args":{"group":{"call":"find_cards","args":{"players":["SELF"],"zones":["DECK"]}}}}}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	for (auto count = 0; count <= 2; ++count)
	{
		CAPTURE(count);
		if (count != 0)
		{
			modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});
		}
		modify.set_life_points(player, 8000);
		selector.calls = 0;
		execution::Context context{player, source};
		REQUIRE(executor.resolve_effect(*activated, context));
		CHECK(query.life_points(player) == 8000 + count);
		CHECK(selector.calls == (count == 0 ? 0 : 1));
	}
}

TEST_CASE("execution::DecisionDriver 可选选卡区分主动放过和非法答复")
{
	constexpr domain::CardCode code{70100005};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(
		code,
		trigger_monster(R"(
			{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":0,"max":2},"bind":"selected"},
			{"call":"recover_life","args":{"players":["SELF"],"amount":100}}
		)",
		                false)
	);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);

	class Selector final : public TestSelector
	{
	public:
		execution::Group answer;

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision&) noexcept -> execution::Group override
		{
			return answer;
		}
	} selector{};

	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	auto& candidate = world.create_card(player, code);
	execution::Context context{player, source};
	modify.set_life_points(player, 8000);
	modify.move_to_deck_top(candidate, {domain::Reason::RULE});
	modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});

	SUBCASE("放过后继续执行")
	{
		REQUIRE(executor.resolve_effect(*activated, context));
		CHECK(query.life_points(player) == 8100);
	}
	SUBCASE("非法答复中止结算")
	{
		SUBCASE("混入候选外的同名实例")
		{
			selector.answer = execution::Group{state::reference_slots_type{candidate, source}};
		}
		SUBCASE("重复选择同一实例")
		{
			selector.answer = execution::Group{state::reference_slots_type{candidate, candidate}};
		}
		CHECK_FALSE(executor.resolve_effect(*activated, context));
		CHECK(context.frame.bindings.empty());
		CHECK(query.life_points(player) == 8000);
	}
}

TEST_CASE("execution::DSL C2 效果通常召唤的发动阶段和表示集合")
{
	constexpr domain::CardCode code{70100006};
	auto json = nlohmann::json::parse(R"({
		"identity":{"trap":{"tags":["NORMAL"]}},
		"effects":[{"type":"activated","activation":{"mode":"activation","phases":["MAIN_1","MAIN_2"]},
			"effect":[{"call":"grant_normal_summon","args":{
				"cards":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},
				"consume_turn_limit":false,"positions":["FACE_DOWN_DEFENSE"],"optional":false
			}}]}]
	})");
	auto& effect = json["effects"][0];
	auto& phases = effect["activation"]["phases"];
	auto& positions = effect["effect"][0]["args"]["positions"];
	auto script = read_inline_script(code, json.dump());
	REQUIRE(script.has_value());
	auto& activated = std::get<dsl::ActivatedEffect>(script->effects.front().body);
	CHECK(std::get<dsl::CardActivation>(activated.activation).phases == utility::EnumMask{domain::Phase::MAIN_1, domain::Phase::MAIN_2});
	SUBCASE("没有合法表示")
	{
		positions = nlohmann::json::array();
	}
	SUBCASE("不允许通常召唤为表侧守备")
	{
		positions = {"FACE_UP_ATTACK", "FACE_UP_DEFENSE"};
		auto& args = std::get<dsl::ActionCall>(activated.effect.front()).args;
		std::get<dsl::EnumSetConstant>(args.at(2)).mask = domain::face_up_positions.value();
		CHECK(content::validate_script(inline_environment.vocabulary, *script, "<direct>").has_value());
	}
	SUBCASE("空阶段列表")
	{
		phases = nlohmann::json::array();
	}
	SUBCASE("重复阶段")
	{
		phases = {"MAIN_1", "MAIN_1"};
	}
	CHECK_FALSE(read_inline_script(code, json.dump()).has_value());
}

TEST_CASE("execution::DSL 方程式②的快速效果窗口、必含来源和独立结算语句")
{
	constexpr domain::CardCode code{70100006};
	auto json = nlohmann::json::parse(R"({
		"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"MACHINE","level":2,"attack":200,"defense":1500}},
		"effects":[{"type":"activated","activation":{"mode":"quick","phases":["MAIN_1","MAIN_2"],"turn_player":"OPPONENT"},
			"usage":{"kind":"CHAIN_PER_CARD","count":1,"verb":"ACTIVATE"},
			"condition":{"call":"can_synchro_summon","args":{"required_material":{"call":"this_card"}}},
			"effect":[{"call":"synchro_summon_after_resolution","args":{"required_material":{"call":"this_card"}}}]}]
	})");
	auto script = read_inline_script(code, json.dump());
	REQUIRE(script);
	const auto& active = std::get<dsl::ActivatedEffect>(script->effects.front().body);
	const auto& quick = std::get<dsl::Quick>(active.activation);
	const auto& usage = script->effects.front().usage;
	REQUIRE(usage.has_value());
	CHECK(usage->kind.contains(dsl::UsageKind::CHAIN_PER_CARD));
	CHECK(usage->persistent_kinds().empty());
	CHECK(usage->verb == dsl::RestrictionVerb::ACTIVATE);
	CHECK(quick.turn_player == domain::RelativePlayer::OPPONENT);
	CHECK(quick.phases == utility::EnumMask{domain::Phase::MAIN_1, domain::Phase::MAIN_2});

	auto& effect = json["effects"][0];
	auto& window = effect["activation"];
	auto& body = effect["effect"];
	SUBCASE("重复阶段")
	{
		window["phases"] = {"MAIN_1", "MAIN_1"};
	}
	SUBCASE("回合方必须是单一相对玩家")
	{
		window["turn_player"] = "EVENT_PLAYER";
	}
	SUBCASE("不再从快速效果窗口读取次数")
	{
		window["once_per_chain"] = true;
	}
	SUBCASE("同链只限制发动次数")
	{
		effect["usage"]["verb"] = "APPLY";
	}
	SUBCASE("不允许零次")
	{
		effect["usage"]["count"] = 0;
	}
	SUBCASE("起动效果不能声明同链限次")
	{
		window = {{"mode", "ignition"}};
	}
	SUBCASE("不允许后续处理")
	{
		body.push_back(body.front());
	}
	SUBCASE("不允许嵌套请求")
	{
		body = nlohmann::json::array({{{"if", true}, {"then", body}}});
	}
	SUBCASE("不能在代价中请求同调")
	{
		effect["cost"] = body;
	}
	SUBCASE("不得替换发动来源")
	{
		body[0]["args"]["required_material"] = {{"call", "event_card"}};
	}
	CHECK_FALSE(read_inline_script(code, json.dump()).has_value());
}

TEST_CASE("execution::DSL 自由响应提示按来源和方向校验,双方提示只展开方向集合")
{
	constexpr domain::CardCode code{70100006};
	auto json = nlohmann::json::parse(R"({
		"identity":{"spell":{"tags":["QUICK_PLAY"]}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},"hint_timing":[
			{"phase":"END","side":"OPPONENT"},
			{"damage_step":"BEFORE_CALCULATION"},
			{"event":"NORMAL_SUMMON_SUCCESS","side":"SELF"}
		]}]
	})");
	auto& effect = json["effects"][0];
	auto& timings = effect["hint_timing"];
	auto script = read_inline_script(code, json.dump());
	REQUIRE(script.has_value());
	auto& hints = std::get<dsl::ActivatedEffect>(script->effects.front().body).hint_timing;
	REQUIRE(hints.size() == 3);
	CHECK(hints[0].sides == utility::EnumMask{domain::RelativePlayer::OPPONENT});
	CHECK(hints[1].sides.size() == 2);
	CHECK(hints[2].sides == utility::EnumMask{domain::RelativePlayer::SELF});
	SUBCASE("显式双方与省略方向等价")
	{
		timings[1]["side"] = "BOTH";
		const auto both = read_inline_script(code, json.dump());
		REQUIRE(both.has_value());
		CHECK(std::get<dsl::ActivatedEffect>(both->effects.front().body).hint_timing == hints);
		return;
	}
	SUBCASE("共享校验拒绝重叠方向")
	{
		hints.push_back({.source = hints.front().source});
		CHECK(content::validate_script(inline_environment.vocabulary, *script, "<direct>").has_value());
		timings.push_back({{"phase", "END"}});
	}
	SUBCASE("空方向集合")
	{
		hints.front().sides = {};
		CHECK(content::validate_script(inline_environment.vocabulary, *script, "<direct>").has_value());
		timings[0]["side"] = "EVENT_PLAYER";
	}
	SUBCASE("空列表")
	{
		timings = nlohmann::json::array();
	}
	SUBCASE("多个来源")
	{
		timings[0]["event"] = "NORMAL_SUMMON_SUCCESS";
	}
	SUBCASE("尚无窗口")
	{
		timings[2]["event"] = "EQUIPPED";
	}
	SUBCASE("指定事件响应")
	{
		effect["activation"]["source"] = {{"event", "NORMAL_SUMMON_SUCCESS"}};
	}
	SUBCASE("普通魔法")
	{
		json["identity"]["spell"]["tags"] = {"NORMAL"};
	}
	CHECK_FALSE(read_inline_script(code, json.dump()).has_value());
}

TEST_CASE("execution::DSL 直接构造与 JSON 读取的程序按相同规则校验和执行")
{
	constexpr domain::CardCode code{70100006};
	dsl::CardScript direct{.identity = dsl::CardIdentity{code, dsl::CardIdentity::Spell{}, {domain::CardSubtype::NORMAL}}};
	dsl::ActivatedEffect activated{};
	activated.condition = dsl::Expression{dsl::Literal{.value = true}};
	dsl::ActionCall payment{.primitive = dsl::Primitive::PAY_LIFE};
	payment.args.push_back(dsl::Expression{dsl::Literal{.value = std::int64_t{500}}});
	activated.cost.emplace_back(std::move(payment));
	auto json = nlohmann::json::parse(R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},"condition":true,
			"cost":[{"call":"pay_life","args":{"amount":500}}],"effect":[]}]
	})");
	auto& effect = json["effects"][0];
	auto& action = std::get<dsl::ActionCall>(activated.cost.front());
	auto valid = false;
	SUBCASE("合法支付")
	{
		valid = true;
	}
	SUBCASE("条件不能直接返回卡片")
	{
		activated.condition = dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::EVENT_CARD}};
		effect["condition"] = {{"call", "event_card"}};
	}
	SUBCASE("离开候选作用域")
	{
		dsl::PrimitiveCall query{.primitive = dsl::Primitive::IS_FACE_UP};
		query.args.push_back(dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::CANDIDATE_CARD}});
		activated.condition = dsl::Expression{std::move(query)};
		effect["condition"] = nlohmann::json::parse(R"({"call":"is_face_up","args":{"card":{"call":"$"}}})");
	}
	SUBCASE("支付金额类型错误")
	{
		action.args.front() = dsl::Expression{dsl::Literal{.value = false}};
		effect["cost"][0]["args"]["amount"] = false;
	}
	SUBCASE("缺少必填参数")
	{
		action.args.clear();
		effect["cost"][0]["args"].clear();
	}
	SUBCASE("查询不能作为动作")
	{
		action = {.primitive = dsl::Primitive::THIS_CARD};
		effect["cost"][0] = {{"call", "this_card"}};
	}
	SUBCASE("动作不能作为查询")
	{
		activated.condition = dsl::Expression{dsl::PrimitiveCall{.primitive = dsl::Primitive::PAY_HALF_LIFE}};
		effect["condition"] = {{"call", "pay_half_life"}};
	}
	SUBCASE("支付阶段错误")
	{
		activated.effect.swap(activated.cost);
		effect["effect"].swap(effect["cost"]);
	}
	SUBCASE("无返回值不能绑定")
	{
		action.binding = dsl::BindingId{1};
		effect["cost"][0]["bind"] = "paid";
	}
	SUBCASE("引用未定义的绑定")
	{
		action.args.front() = dsl::Expression{dsl::BindingRef{dsl::BindingId{1}}};
		effect["cost"][0]["args"]["amount"] = {{"var", "missing"}};
	}
	SUBCASE("绑定的整数不能用于布尔条件")
	{
		dsl::ActionCall draw{.primitive = dsl::Primitive::DRAW, .binding = dsl::BindingId{1}};
		const auto* players = inline_environment.vocabulary.types().find("players");
		REQUIRE(players != nullptr);
		draw.args.emplace_back(dsl::EnumSetConstant{.type = players->id, .mask = 1});
		draw.args.emplace_back(dsl::Literal{.value = std::int64_t{1}});
		activated.effect.emplace_back(std::move(draw));
		activated.effect.emplace_back(dsl::Guard{dsl::Expression{dsl::BindingRef{dsl::BindingId{1}}}});
		effect["effect"] = nlohmann::json::parse(R"([{"call":"draw","args":{"players":["SELF"],"count":1},"bind":"count"},{"guard":{"var":"count"}}])");
	}
	SUBCASE("卡种与标签不符")
	{
		direct.identity.subtypes.add_with(domain::CardSubtype::COUNTER);
		json["identity"]["spell"]["tags"].push_back("COUNTER");
	}

	direct.effects.push_back({.index = 0, .body = std::move(activated)});
	const auto error = content::validate_script(inline_environment.vocabulary, direct, "<direct>");
	content::Diagnostics diagnostics{};
	const auto parsed = read_inline_script(code, json.dump(), &diagnostics);
	REQUIRE(error.has_value() == !valid);
	REQUIRE(parsed.has_value() == valid);
	if (!valid)
	{
		CHECK(error->path.starts_with("<direct>."));
		REQUIRE_FALSE(diagnostics.empty());
		CHECK(diagnostics.front().path.starts_with("<inline>."));
		return;
	}

	for (const auto* script: std::array<const dsl::CardScript*, 2>{&direct, &*parsed})
	{
		state::State world{};
		TestSelector selector{};
		execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		constexpr auto player = domain::Player::FIRST;
		state::Modify{world}.set_life_points(player, 8000);
		execution::Context context{player, world.create_card(player, code)};
		const auto* body = first_activated(*script);
		REQUIRE(body != nullptr);
		REQUIRE(executor.execute(*body, context).has_value());
		CHECK(state::Query{world}.life_points(player) == 7500);
	}
}

TEST_CASE("execution::DSL 缺少当前事件时保留未知判定")
{
	constexpr domain::CardCode code{70500026};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	const auto* activated = first_activated(*cards->find_script(code));
	REQUIRE(activated != nullptr);
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	constexpr auto player = domain::Player::FIRST;
	state::Modify{world}.set_life_points(player, 8000);
	execution::Context context{player, world.create_card(player, code)};
	CHECK(executor.can_activate(*activated, context).verdict == execution::Feasibility::UNKNOWN);
}

TEST_CASE("execution::DSL 拒绝在分支中把抽卡张数当作卡片组")
{
	constexpr domain::CardCode code{70100006};
	// 绑定的实抽数是整数,不能当成卡片组
	content::Diagnostics errors{};
	const auto script = read_inline_script(
		code,
		trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":1},"bind":"drawn"},
		{"if":true,"then":[{"guard":{"gt":[{"call":"group_size","args":{"group":{"var":"drawn"}}},0]}}]}
	)",
		                false),
		&errors
	);
	CHECK_FALSE(script.has_value());
	REQUIRE(errors.size() == 1);
	CHECK(errors.front().path == "<inline>.effects[0].effect[1].then[0].guard.gt[0].args.group");
}

TEST_CASE("execution::Interpreter 电子龙的出场条件按控制者统计额外怪兽区")
{
	constexpr domain::CardCode cyber{70095154}, ultimate{23995346};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{cyber, ultimate});
	REQUIRE(cards.has_value());
	const auto* effect = cards->find_effect({.code = cyber, .index = 0});
	REQUIRE(effect != nullptr);
	const auto* summon = std::get_if<dsl::UnclassifiedSpecialSummon>(&effect->body);
	REQUIRE(summon != nullptr);
	REQUIRE(summon->spec.condition.has_value());

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, cyber);
	modify.move_to_hand(source, {domain::Reason::RULE});
	execution::Context context{player, source};

	auto& opponent = world.create_card(domain::Player::SECOND, ultimate);
	modify.place(opponent, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX1, .position = domain::Position::FACE_UP_ATTACK});
	const auto only_opponent = executor.interpreter().evaluate(*summon->spec.condition, context);
	REQUIRE(only_opponent.has_value());
	CHECK(std::get<execution::Boolean>(*only_opponent));

	const dsl::EffectRef route{cyber, 0};
	const auto& interpreter = executor.interpreter();
	const auto frame = interpreter.bind_special_summon(route, player, source, {});
	REQUIRE(frame.has_value());
	CHECK(frame->bindings.empty());
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{execution::Group{}}));
	CHECK_FALSE(interpreter.bind_special_summon(dsl::SummonProcedureRef{cyber, 0}, player, source, {}));

	auto& own = world.create_card(player, ultimate);
	modify.place(own, domain::ExtraMonsterPlacement{.column = domain::FieldColumn::EX2, .position = domain::Position::FACE_UP_ATTACK});
	const auto both = executor.interpreter().evaluate(*summon->spec.condition, context);
	REQUIRE(both.has_value());
	CHECK_FALSE(std::get<execution::Boolean>(*both));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, {}));
	CHECK(selector.calls == 0);
}

TEST_CASE("execution::Interpreter 亚白龙只绑定指定的未公开白龙,执行支付时才展示")
{
	constexpr domain::CardCode alternative{38517737}, blue_eyes{89631139};
	constexpr auto player = domain::Player::FIRST;
	constexpr auto opponent = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{alternative, blue_eyes});
	REQUIRE(cards.has_value());
	const dsl::SummonProcedureRef route{alternative, 0};
	const auto* script = cards->find_script(alternative);
	REQUIRE(script != nullptr);
	const auto* spec = script->find_special_summon(route);
	REQUIRE(spec != nullptr);
	REQUIRE(spec->inputs.size() == 1);
	CHECK(script->find_special_summon(dsl::EffectRef{alternative, 0}) == nullptr);

	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	const auto& interpreter = executor.interpreter();
	auto& source = world.create_card(player, alternative);
	auto& first = world.create_card(player, blue_eyes);
	auto& second = world.create_card(player, blue_eyes);
	auto& visible = world.create_card(player, blue_eyes);
	auto& other = world.create_card(opponent, blue_eyes);
	auto& grave = world.create_card(player, blue_eyes);
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(first, {domain::Reason::RULE});
	modify.move_to_hand(second, {domain::Reason::RULE});
	modify.move_to_hand(visible, {domain::Reason::RULE}, domain::Position::FACE_UP_ATTACK);
	modify.move_to_hand(other, {domain::Reason::RULE});
	modify.move_to_graveyard(grave, {domain::Reason::RULE});
	const auto before = world.hash();
	const execution::Group chosen{state::reference_slots_type{second}};
	const std::array inputs{chosen};
	state::State foreign{};
	auto& foreign_source = foreign.create_card(player, alternative);
	state::Modify{foreign}.move_to_hand(foreign_source, {domain::Reason::RULE});
	CHECK_FALSE(interpreter.bind_special_summon(route, player, foreign_source, inputs));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, {}));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{chosen, chosen}));
	CHECK_FALSE(interpreter.bind_special_summon(route, opponent, source, std::array{execution::Group{state::reference_slots_type{other}}}));
	CHECK_FALSE(interpreter.bind_special_summon(dsl::SummonProcedureRef{blue_eyes, 0}, player, source, inputs));
	for (const auto& invalid: std::array<state::reference_slots_type, 6>{{{}, {first, second}, {source}, {visible}, {other}, {grave}}})
	{
		CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{execution::Group{invalid}}));
	}

	auto frame = interpreter.bind_special_summon(route, player, source, inputs);
	REQUIRE(frame.has_value());
	const auto* binding = frame->find(spec->inputs.front().binding);
	REQUIRE(binding != nullptr);
	CHECK(std::get<execution::Group>(binding->value()) == chosen);
	CHECK(world.hash() == before);
	CHECK(executor.take_disclosures().empty());

	execution::Context context{player, source};
	context.frame = std::move(*frame);
	context.mode = execution::InvokeMode::PAY_COST;
	REQUIRE(interpreter.execute(spec->cost, context).has_value());
	const auto disclosures = executor.take_disclosures();
	REQUIRE(disclosures.size() == 1);
	CHECK(disclosures.front().viewers == utility::EnumMask{opponent});
	CHECK(disclosures.front().cards == std::vector{blue_eyes});
	CHECK(world.hash() == before);
	CHECK(interpreter.bind_special_summon(route, player, source, inputs).has_value());
	CHECK(selector.calls == 0);
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, inputs));
}

TEST_CASE("execution::Interpreter 主动特召按定义定位路线,后项按已绑定的实际输入检查")
{
	constexpr domain::CardCode code{70100018};
	constexpr auto player = domain::Player::FIRST;
	// 仅验证两条定义的分派和输入依赖,不执行支付或召唤
	const TempDirectory directory{"cg-test-special-summon-inputs"};
	write_script(directory.path(),
	             "70100018.json",
	             R"({
		"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":0,"defense":0}},
		"effects":[
			{"type":"unclassified_special_summon","source_zones":["HAND"]},
			{"type":"unclassified_special_summon","source_zones":["HAND"],"inputs":[
				{"type":"cards","bind":"own","players":["SELF"],"zones":["HAND"],"min":1,"max":2,"exclude_source":true},
				{"type":"cards","bind":"other","players":["OPPONENT"],"zones":["GRAVEYARD"],
					"min":{"call":"group_size","args":{"group":{"var":"own"}}},"max":2}
			]}
		]
	})");
	const TestEnvironment environment{std::array{directory.path()}};
	const auto cards = environment.library.build(std::array{code});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	const auto& interpreter = executor.interpreter();
	auto& source = world.create_card(player, code);
	auto& first = world.create_card(player, code);
	auto& second = world.create_card(player, code);
	auto& other = world.create_card(domain::Player::SECOND, code);
	auto& another = world.create_card(domain::Player::SECOND, code);
	for (auto* card: {&source, &first, &second})
	{
		modify.move_to_hand(*card, {domain::Reason::RULE});
	}
	modify.move_to_graveyard(other, {domain::Reason::RULE});
	modify.move_to_graveyard(another, {domain::Reason::RULE});
	const auto before = world.hash();
	const dsl::EffectRef route{code, 1};
	const execution::Group one{state::reference_slots_type{first}};
	const execution::Group opposite{state::reference_slots_type{other}};
	const std::array inputs{one, opposite};
	CHECK(interpreter.bind_special_summon(dsl::EffectRef{code, 0}, player, source, {}).has_value());
	CHECK_FALSE(interpreter.bind_special_summon(dsl::EffectRef{code, 0}, player, source, inputs));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, {}));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{opposite, one}));
	const execution::Group excluded{state::reference_slots_type{source}};
	const execution::Group repeated{state::reference_slots_type{first, first}};
	const execution::Group pair{state::reference_slots_type{first, second}};
	const execution::Group opposite_pair{state::reference_slots_type{other, another}};
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{excluded, opposite}));
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{repeated, opposite_pair}));
	CHECK(interpreter.bind_special_summon(route, player, source, std::array{pair, opposite_pair}).has_value());
	CHECK_FALSE(interpreter.bind_special_summon(route, player, source, std::array{pair, opposite}));
	const auto frame = interpreter.bind_special_summon(route, player, source, inputs);
	REQUIRE(frame.has_value());
	CHECK(frame->bindings.size() == 2);
	CHECK(world.hash() == before);
	CHECK(selector.calls == 0);
	CHECK(executor.take_disclosures().empty());
}

TEST_CASE("execution::Interpreter 嵌套筛选在短路和失败后恢复外围候选")
{
	constexpr domain::CardCode code{70100006};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{
			"type":"activated","activation":{"mode":"activation"},
			"condition":{"call":"exists_matching","args":{
				"players":["SELF"],"zones":["HAND"],"min":1,
				"filter":{"and":[
					{"call":"exists_matching","args":{
						"players":["SELF"],"zones":["GRAVEYARD"],"min":1,
						"filter":{"or":[
							{"ne":[{"call":"$"},{"call":"this_card"}]},
							{"eq":[{"call":"$"},{"call":"event_card"}]}
						]}
					}},
					{"eq":[{"call":"$"},{"call":"this_card"}]}
				]}
			}},"effect":[]
		}]
	})");
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	REQUIRE(activated->condition.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	auto& other = world.create_card(player, code);
	execution::Context context{player, source};
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_graveyard(other, {domain::Reason::RULE});
	// 内层候选是另一张同名卡,短路跳过缺失的事件卡。回到外层后 $ 应重新指向来源
	const auto value = executor.interpreter().evaluate(*activated->condition, context);
	REQUIRE(value.has_value());
	CHECK(std::get<execution::Boolean>(*value));
	CHECK(context.frame.element_scopes.empty());

	// 交换两张卡后内层必须读取事件卡,失败时也要退出两层作用域
	modify.move_to_graveyard(source, {domain::Reason::RULE});
	modify.move_to_hand(other, {domain::Reason::RULE});
	CHECK_FALSE(executor.interpreter().evaluate(*activated->condition, context).has_value());
	CHECK(context.frame.element_scopes.empty());
}

TEST_CASE("execution::Interpreter 作用域参数之后的普通实参仍在选卡前求值")
{
	constexpr domain::CardCode code{70100006};
	constexpr auto player = domain::Player::FIRST;
	const auto script = read_inline_script(code,
	                                       R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{
			"type":"activated","activation":{"mode":"activation"},
			"target":[{"call":"pick_target","args":{
				"players":["SELF"],"zones":["HAND"],"min":1,"max":1,
				"filter":true,"exclude_source":{"eq":[{"call":"event_card"},{"call":"this_card"}]}
			},"bind":"target"}],"effect":[]
		}]
	})");
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	auto& other = world.create_card(player, code);
	modify.move_to_hand(source, {domain::Reason::RULE});
	modify.move_to_hand(other, {domain::Reason::RULE});
	execution::Context context{player, source};
	CHECK_FALSE(executor.interpreter().execute(activated->target, context).has_value());
	CHECK(context.frame.bindings.empty());
	CHECK(selector.calls == 0);

	context.event.emplace(domain::EventCode::RETURNED_TO_HAND, source);
	REQUIRE(executor.can_activate(*activated, context).feasible());
	CHECK(selector.calls == 0);
	REQUIRE(executor.activate(*activated, context));
	CHECK(selector.calls == 1);
	REQUIRE(context.frame.bindings.size() == 1);
	const auto selected = std::get<execution::Group>(context.frame.bindings.begin()->second.value());
	REQUIRE(selected.size() == 1);
	CHECK(&selected.begin()->get() == &other);
}

TEST_CASE("execution::DSL 嵌套条件缺少事件卡时求值失败向上传播")
{
	constexpr domain::CardCode code{70100006};
	const auto script = read_inline_script(
		code,
		trigger_monster(R"(
		{"if":true,"then":[{"guard":{"call":"is_face_up","args":{"card":{"call":"event_card"}}}}]}
	)",
		                false)
	);
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, world.create_card(domain::Player::FIRST, code)};
	CHECK_FALSE(executor.resolve_effect(*activated, context));
}

TEST_CASE("execution::Interpreter 循环内提前返回保留此前抽卡不足的结果")
{
	constexpr domain::CardCode code{70100007};
	constexpr auto player = domain::Player::FIRST;
	// 卡组只剩一张,应抽二。相同绑定比较两次,循环第二次返回,第三次和循环后都不再回复
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":2},"bind":"drawn"},
		{"if":{"gt":[{"var":"drawn"},0]},"then":[
			{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"item","do":[
				{"call":"recover_life","args":{"players":["SELF"],"amount":100}},
				{"if":{"eq":[{"var":"drawn"},1]},"then":[
					{"guard":{"not":{"call":"is_code","args":{"card":{"var":"item"},"code":70100008}}}}
				]}
			]}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	auto& source = world.create_card(player, code);
	modify.set_life_points(player, 8000);
	modify.move_to_hand(world.create_card(player, code), {domain::Reason::RULE});
	modify.move_to_hand(world.create_card(player, domain::CardCode{70100008}), {domain::Reason::RULE});
	modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});
	execution::Context probe{player, source};
	probe.mode = execution::InvokeMode::DRY_RUN;
	const auto dry_run = executor.resolve_effect(*activated, probe);
	REQUIRE(dry_run.has_value());
	CHECK(dry_run->losers.empty());
	REQUIRE(probe.frame.bindings.size() == 1);
	CHECK(std::get<execution::Integer>(probe.frame.bindings.begin()->second.value()) == execution::Integer{0});
	CHECK(query.life_points(player) == 8000);
	CHECK(probe.pending_events.empty());
	execution::Context context{player, source};
	const auto result = executor.resolve_effect(*activated, context);
	REQUIRE(result.has_value());
	CHECK(result->losers == utility::EnumMask{player});
	CHECK(result->reason == domain::WinReason::DECK_OUT);
	CHECK(query.life_points(player) == 8200);
	CHECK(query.count_zone_card(player, domain::Zone::HAND) == 3);
}

TEST_CASE("execution::Interpreter 下一轮迭代正常返回保留上一轮的败方")
{
	constexpr domain::CardCode code{70100009};
	constexpr auto player = domain::Player::FIRST;
	// 第一轮抽不足一张,第二轮不再抽卡。用回复次数确认Guard返回的位置
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"item","do":[
			{"call":"recover_life","args":{"players":["SELF"],"amount":100}},
			{"guard":{"call":"is_code","args":{"card":{"var":"item"},"code":70100009}}},
			{"call":"draw","args":{"players":["SELF"],"count":1}}
		]},
		{"call":"recover_life","args":{"players":["SELF"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{player, world.create_card(player, code)};
	modify.set_life_points(player, 8000);
	modify.move_to_hand(world.create_card(player, code), {domain::Reason::RULE});
	modify.move_to_hand(world.create_card(player, domain::CardCode{70100008}), {domain::Reason::RULE});
	const auto result = executor.resolve_effect(*activated, context);
	REQUIRE(result.has_value());
	CHECK(result->losers == utility::EnumMask{player});
	CHECK(result->reason == domain::WinReason::DECK_OUT);
	CHECK(query.life_points(player) == 8200);
}

TEST_CASE("execution::Interpreter 无法表示的混合败因不按最后一条语句判胜")
{
	// 只测试解释器对未支持组合的报错,不以该夹具推断实卡胜负
	constexpr domain::CardCode code{70100012};
	const auto script = read_inline_script(code,
	                                       trigger_monster(R"(
		{"call":"draw","args":{"players":["SELF"],"count":1}},
		{"call":"effect_damage","args":{"players":["OPPONENT"],"amount":1000}}
	)",
	                                                       false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{domain::Player::FIRST, world.create_card(domain::Player::FIRST, code)};
	modify.set_life_points(domain::Player::FIRST, 8000);
	modify.set_life_points(domain::Player::SECOND, 1000);
	CHECK_FALSE(executor.resolve_effect(*activated, context));
	CHECK(state::Query{world}.life_points(domain::Player::SECOND) == 0);
}

TEST_CASE("execution::EffectExecutor 比较两个组")
{
	constexpr domain::CardCode source_code{70200070};
	constexpr domain::CardCode filler_code{70200071};

	const auto make = [](const std::string_view lhs_zones, const std::string_view rhs_zones) -> std::string
	{
		return std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"condition":{{"eq":[{{"call":"find_cards","args":{{"players":["SELF"],"zones":{}}}}},{{"call":"find_cards","args":{{"players":["SELF"],"zones":{}}}}}]}},"effect":[{{"call":"draw","args":{{"players":["SELF"],"count":1}}}}]}}]}})",
			lhs_zones,
			rhs_zones
		);
	};

	const auto run = [&](const std::string& text) -> bool
	{
		const auto script = read_inline_script(source_code, text);
		REQUIRE(script.has_value());
		const auto* activated = first_activated(*script);
		REQUIRE(activated != nullptr);

		state::State world{};
		state::Modify modify{world};
		TestSelector selector{};
		std::mt19937_64 random{1234};

		auto& source = world.create_card(domain::Player::FIRST, source_code);
		auto& deck_card = world.create_card(domain::Player::FIRST, filler_code);

		modify.move_to_hand(source, {domain::Reason::RULE});
		modify.move_to_deck_top(deck_card, {domain::Reason::RULE});

		execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
		execution::Context context{domain::Player::FIRST, source};

		return executor.execute(*activated, context).has_value();
	};

	// 同一区域两次查询 -> 两个组相同
	CHECK(run(make(R"(["DECK"])", R"(["DECK"])")));
	// 卡组与墓地 -> 组不同
	CHECK_FALSE(run(make(R"(["DECK"])", R"(["GRAVEYARD"])")));
}

TEST_CASE("execution::DSL C4 连接词只能标在动作上")
{
	constexpr domain::CardCode code{70100006};
	constexpr std::array<std::string_view, 4> statements
	{
			R"({"guard":true})",
			R"({"if":true,"then":[]})",
			R"({"foreach":{"call":"event_cards"},"as":"card","do":[]})",
			R"({"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":1,"max":1}})",
	};
	for (const auto statement: statements)
	{
		CAPTURE(statement);
		auto script = read_inline_script(code, trigger_monster(statement, false));
		REQUIRE(script.has_value());

		// 直接修改已通过校验的 DSL,验证选卡限制也适用于其他前端
		auto& activated = std::get<dsl::ActivatedEffect>(script->effects.front().body);
		if (auto* selection = std::get_if<dsl::ActionCall>(&activated.effect.front()))
		{
			selection->conjunction = dsl::Conjunction::THEN;
			const auto error = content::validate_script(inline_environment.vocabulary, *script, "<direct>");
			REQUIRE(error.has_value());
			CHECK(error->path.ends_with(".conjunction"));
		}

		auto invalid = nlohmann::json::parse(statement);
		invalid["conjunction"] = "THEN";
		CHECK_FALSE(read_inline_script(code, trigger_monster(invalid.dump(), false)).has_value());
	}
}

TEST_CASE("execution::EffectExecutor C4 同环的同时处理、后续处理与空分支")
{
	constexpr domain::CardCode watcher{70500060};
	constexpr auto player = domain::Player::FIRST;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{watcher});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	TestSelector selector{};
	execution::EffectExecutor executor{world, g_random, selector.decisions, *cards};
	auto& source = world.create_card(player, watcher);
	modify.place(source, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.move_to_deck_top(world.create_card(player, watcher), {domain::Reason::RULE});
	modify.move_to_deck_top(world.create_card(player, watcher), {domain::Reason::RULE});

	std::string body{R"({"call":"draw","args":{"players":["SELF"],"count":1}},)"};
	bool current = true;
	bool second_draw = false;
	bool increased = false;
	SUBCASE("同时处理的两条记录只触发一次")
	{
		body += R"({"conjunction":"ALSO","call":"draw","args":{"players":["SELF"],"count":1}})";
		second_draw = true;
	}
	SUBCASE("先后抽卡分别触发场合,只有后一次可选发时")
	{
		body += R"({"conjunction":"ALSO_AFTER_THAT","call":"draw","args":{"players":["SELF"],"count":1}})";
		second_draw = true;
		current = false;
	}
	SUBCASE("后续处理没有卡片事件也会错过抽卡时点")
	{
		body += R"({"conjunction":"THEN","call":"grant_numeric_property","args":{
			"cards":{"call":"find_cards","args":{"players":["SELF"],"zones":["MONSTER"]}},
			"property":"ATTACK","amount":1000,"lifetime":"UNTIL_END_OF_TURN"}})";
		current = false;
		increased = true;
	}
	SUBCASE("没有执行的分支不截断时点")
	{
		body += R"({"if":false,"then":[{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}]})";
	}
	SUBCASE("进入分支后只做判断并提前返回,仍保留抽卡时点")
	{
		body += R"({"if":true,"then":[{"guard":false},{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}]})";
	}
	SUBCASE("选到空组时不执行循环内的后续动作")
	{
		body += R"(
			{"call":"pick_resolution","args":{"players":["SELF"],"zones":["GRAVEYARD"],"min":1,"max":1},"bind":"selected"},
			{"foreach":{"var":"selected"},"as":"card","do":[
				{"conjunction":"THEN","call":"recover_life","args":{"players":["SELF"],"amount":100}}
			]})";
	}
	SUBCASE("执行到嵌套分支里的动作时才划分时点")
	{
		body += R"({"if":true,"then":[
			{"foreach":{"call":"find_cards","args":{"players":["SELF"],"zones":["HAND"]}},"as":"card","do":[
				{"conjunction":"THEN","call":"draw","args":{"players":["SELF"],"count":1}}
			]}
		]})";
		second_draw = true;
		current = false;
	}
	const auto script = read_inline_script(watcher, trigger_monster(body, false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	execution::Context context{player, source};
	REQUIRE(executor.resolve_effect(*activated, context).has_value());
	CHECK(executor.state_resolver().effective_monster_attack(source) == (increased ? 2000 : 1000));
	const execution::EventWindowList windows{context.pending_events.begin(), context.pending_events.end()};
	REQUIRE(windows.size() == (second_draw ? 2 : 1));
	CHECK(windows.front().current == current);
	if (second_draw)
	{
		CHECK(windows.back().current);
		CHECK(windows.back().same_batch == current);
	}
	const auto triggers = executor.collect_triggered(windows, player);
	CHECK(triggers.size() == (increased ? 1 : second_draw && !current ? 3 : 2));
}

TEST_CASE("execution::Interpreter shuffle_deck 只在执行到洗牌语句时切洗")
{
	constexpr auto player = domain::Player::FIRST;
	constexpr domain::CardCode code{70100004};
	constexpr domain::CardCode monster{70500001};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{monster});
	REQUIRE(cards.has_value());
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{42};
	execution::EffectExecutor executor{world, random, selector.decisions, *cards};
	execution::Context context{player, world.create_card(player, code)};
	for (auto index = 0; index < 6; ++index)
	{
		modify.move_to_deck_top(world.create_card(player, monster), {domain::Reason::RULE});
	}

	auto expected = query.collect_zone_card(player, domain::Zone::DECK);
	auto expected_random = random;
	std::string body{R"(
		{"call":"pick_resolution","args":{"players":["SELF"],"zones":["DECK"],"min":1,"max":1},"bind":"selected"},
		{"call":"add_to_hand","args":{"cards":{"var":"selected"}}},
		{"call":"reveal","args":{"cards":{"var":"selected"}}}
	)"};
	// 默认选择牌组底的实例
	const auto selected = expected.front();
	expected.erase(expected.begin());
	bool draw = false;
	SUBCASE("提前返回跳过后续洗牌")
	{
		body += R"(,{"guard":false},{"call":"shuffle_deck","args":{"players":["SELF"]}})";
	}
	SUBCASE("检索后洗牌")
	{
		body += R"(,{"call":"shuffle_deck","args":{"players":["SELF"]}})";
		std::ranges::shuffle(expected, expected_random);
		SUBCASE("只洗牌保留入手时点") {}
		SUBCASE("追加抽卡取洗牌后的顶牌")
		{
			body += R"(,{"conjunction":"THEN","call":"draw","args":{"players":["SELF"],"count":1}})";
			draw = true;
		}
	}

	const auto script = read_inline_script(code, trigger_monster(body, false));
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	REQUIRE(executor.resolve_effect(*activated, context).has_value());
	REQUIRE(context.pending_events.size() == (draw ? 2 : 1));
	const auto& added = context.pending_events.front();
	CHECK(added.code == domain::EventCode::RETURNED_TO_HAND);
	CHECK(added.payload.sole_card() == &selected.get());
	CHECK(added.stage == (draw ? execution::PendingEvent::Stage::EARLIER : execution::PendingEvent::Stage::CURRENT));
	if (draw)
	{
		const auto& drawn = context.pending_events.back();
		CHECK(drawn.code == domain::EventCode::CARD_DRAWN);
		CHECK(drawn.payload.sole_card() == &expected.back().get());
		expected.pop_back();
	}
	CHECK(random == expected_random);
	CHECK(query.collect_zone_card(player, domain::Zone::DECK) == expected);
}

TEST_CASE("execution::EffectExecutor shuffle_deck 支付代价时各席切洗一次,试判保留牌序和随机源")
{
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode code{70100004};
	const auto script = read_inline_script(code,
	                                       R"({
		"identity":{"spell":{"tags":["NORMAL"]}},
		"effects":[{
			"type":"activated","activation":{"mode":"activation"},
			"cost":[{"call":"shuffle_deck","args":{"players":["OPPONENT","SELF"]}}],
			"effect":[{"call":"draw","args":{"players":["SELF"],"count":1}}]
		}]
	})");
	REQUIRE(script.has_value());
	const auto* activated = first_activated(*script);
	REQUIRE(activated != nullptr);
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	TestSelector selector{};
	std::mt19937_64 random{42};
	execution::EffectExecutor executor{world, random, selector.decisions, content::CardSet{inline_environment.vocabulary}};
	execution::Context context{second, world.create_card(second, code)};
	for (const auto player: {first, second})
	{
		for (auto index = 0; index < 6; ++index)
		{
			modify.move_to_deck_top(world.create_card(player, code), {domain::Reason::RULE});
		}
	}
	auto first_deck = query.collect_zone_card(first, domain::Zone::DECK);
	auto second_deck = query.collect_zone_card(second, domain::Zone::DECK);
	auto expected_random = random;
	REQUIRE(executor.can_activate(*activated, context).feasible());
	CHECK(random == expected_random);
	CHECK(query.collect_zone_card(first, domain::Zone::DECK) == first_deck);
	CHECK(query.collect_zone_card(second, domain::Zone::DECK) == second_deck);

	REQUIRE(executor.activate(*activated, context));
	std::ranges::shuffle(first_deck, expected_random);
	std::ranges::shuffle(second_deck, expected_random);
	CHECK(random == expected_random);
	CHECK(query.collect_zone_card(first, domain::Zone::DECK) == first_deck);
	CHECK(query.collect_zone_card(second, domain::Zone::DECK) == second_deck);
}

TEST_CASE("execution::DeckSelection 仅选择者可查看原实例,跨区域返回牌组后关联失效")
{
	constexpr auto first = domain::Player::FIRST;
	state::State world{};
	state::Modify modify{world};
	auto& instance = world.create_card(first, domain::CardCode{70500001});
	modify.move_to_deck_top(instance, {domain::Reason::RULE});
	const execution::Group group{state::reference_slots_type{instance}};
	const execution::DeckSelection selection{group, first};
	const auto& card = selection.cards().front();
	CHECK(card.reveals_deck_card(first));
	CHECK_FALSE(card.reveals_deck_card(domain::Player::SECOND));
	CHECK_FALSE(execution::Card{instance}.reveals_deck_card(first));
	modify.move_to_hand(instance, {domain::Reason::EFFECT});
	modify.move_to_deck_top(instance, {domain::Reason::EFFECT});
	CHECK_FALSE(card.reveals_deck_card(first));
	CHECK(selection.group() == group);
}
