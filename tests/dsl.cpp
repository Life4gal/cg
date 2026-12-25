#include <fstream>

#include <cg/content/vocabulary.hpp>
#include <cg/execution/handler.hpp>
#include <cg/content/card_reader_json.hpp>

#include <doctest/doctest.h>

namespace
{
	using namespace cg;

	const content::Vocabulary vocabulary{};

	class ReadResult
	{
	public:
		std::optional<dsl::CardScript> script;
		content::Diagnostics diagnostics;
	};

	[[nodiscard]] auto read_card(const nlohmann::json& json) -> ReadResult
	{
		content::CardReaderJson reader{vocabulary};
		auto script = reader.read_card_script(domain::CardCode{0}, json, "<test>");

		return {.script = std::move(script), .diagnostics = reader.take_diagnostics()};
	}

	[[nodiscard]] auto make_card(const std::string_view condition, const std::string_view effect) -> nlohmann::json
	{
		const auto text = std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"condition":{},"effect":{}}}]}})",
			condition,
			effect
		);

		return nlohmann::json::parse(text);
	}

	[[nodiscard]] auto filter_with(const std::string_view filter) -> std::string
	{
		return std::format(R"({{"call":"exists_matching","args":{{"players":["OPPONENT"],"zones":["MONSTER"],"min":1,"filter":{}}}}})", filter);
	}

	[[nodiscard]] auto contains_message(const content::Diagnostics& diagnostics, const std::string_view text) -> bool
	{
		return std::ranges::any_of(
			diagnostics,
			[&](const content::Diagnostic& diagnostic) noexcept -> bool
			{
				return diagnostic.message.find(text) != std::string::npos;
			}
		);
	}

	constexpr std::string_view default_effect{R"([{"call":"destroy","args":{"cards":{"call":"find_cards","args":{"players":["OPPONENT"],"zones":["MONSTER"]}},"reason":"EFFECT"}}])"};
}

TEST_CASE("content::Vocabulary is consistent")
{
	CHECK_FALSE(vocabulary.empty());
	CHECK(vocabulary.validate().empty());

	REQUIRE(vocabulary.size() == dsl::vocabulary_table.size());
	auto previous_kind = dsl::PrimitiveKind::PREDICATE;
	std::string_view previous_name;
	for (std::size_t index = 0; index < vocabulary.definitions().size(); ++index)
	{
		const auto& definition = vocabulary.definitions()[index];
		CAPTURE(definition.name);
		REQUIRE(definition.primitive == static_cast<dsl::Primitive>(index));
		CHECK(vocabulary.find(definition.primitive) == &definition);
		const std::string_view name = definition.primitive == dsl::Primitive::CANDIDATE_CARD ? "candidate_card" : std::string_view{definition.name};
		if (previous_kind == definition.kind)
		{
			CHECK(previous_name < name);
		}
		previous_name = name;
		const auto handlers = (execution::primitives::find_handler(definition.primitive) != nullptr) +
		                      (execution::primitives::find_action_handler(definition.primitive) != nullptr) +
		                      (execution::primitives::find_interactive_handler(definition.primitive) != nullptr);
		CHECK(handlers == (definition.kind == dsl::PrimitiveKind::STATIC ? 0 : 1));
		CHECK(dsl::primitive_name(definition.primitive) == definition.name);
		CHECK(std::to_underlying(previous_kind) <= std::to_underlying(definition.kind));
		previous_kind = definition.kind;
	}

	// "是否改变状态"是原语的事实:当前规则 = ACTION 即会改状态,没有例外
	// - 一旦出现例外(如某个 ACTION 其实只读),在注册处用显式 mutating 覆盖,并在此放行该原语
	auto mutating_count = 0uz;
	for (const auto& primitive: vocabulary.definitions())
	{
		CHECK(primitive.mutating == (primitive.kind == dsl::PrimitiveKind::ACTION));

		if (primitive.mutating)
		{
			mutating_count += 1;
		}
	}

	CHECK(mutating_count > 0);
	// 取几个代表:会话原语会改状态,查询/选择不会
	CHECK(vocabulary.find("destroy")->mutating);
	CHECK(vocabulary.find("find_cards")->mutating == false);
	CHECK(vocabulary.find("pick_cost")->mutating == false);
}

TEST_CASE("content::CardReaderJson 主动特召输入的作用域与静态检查")
{
	auto card = nlohmann::json::parse(R"({
		"identity":{"monster":{"tags":["EFFECT"],"attribute":"LIGHT","race":"DRAGON","level":4,"attack":0,"defense":0}},
		"summons":[{"method":"special","source_zones":["HAND"],"once_per_turn":true,
			"inputs":[{"type":"cards","bind":"chosen","players":["SELF"],"zones":["HAND"],"min":1,"max":1}],
			"cost":[{"call":"reveal","args":{"cards":{"var":"chosen"}}}]}],
		"effects":[{"type":"unclassified_special_summon","source_zones":["GRAVEYARD"]}]
	})");
	auto& rule = card["summons"][0];
	auto& effect = card["effects"][0];
	auto& inputs = rule["inputs"];

	SUBCASE("同下标的手续与效果独立解析并允许各自绑定同名变量")
	{
		effect["inputs"] = inputs;
		effect["cost"] = rule["cost"];
		auto result = read_card(card);
		REQUIRE(result.script.has_value());
		auto& script = *result.script;
		const auto code = script.identity.code;
		const auto* first = script.find_special_summon(dsl::SummonProcedureRef{code, 0});
		const auto* second = script.find_special_summon(dsl::EffectRef{code, 0});
		REQUIRE(first != nullptr);
		REQUIRE(second != nullptr);
		CHECK(first->source_zones.contains(domain::Zone::HAND));
		CHECK(second->source_zones.contains(domain::Zone::GRAVEYARD));
		CHECK(std::get<dsl::RuleSpecialProcedure>(script.summons.front()).once_per_turn);
		CHECK(script.find_special_summon(dsl::SummonProcedureRef{code, 1}) == nullptr);
		CHECK(script.find_special_summon(dsl::EffectRef{code, 1}) == nullptr);
		CHECK(script.find_special_summon(dsl::EffectRef{domain::CardCode{1}, 0}) == nullptr);

		// 绕开 JSON 前端构造的重复绑定也必须被共用校验拒绝
		auto& declarations = std::get<dsl::RuleSpecialProcedure>(script.summons.front()).spec.inputs;
		REQUIRE(declarations.size() == 1);
		declarations.push_back(declarations.front());
		const auto error = content::validate_script(vocabulary, script, "<direct>");
		REQUIRE(error.has_value());
		CHECK(error->path == "<direct>.summons[0].inputs[1].bind");
	}
	SUBCASE("未分类特召条件的错误位置对应脚本字段")
	{
		effect["condition"] = {{"call", "this_card"}};
		const auto result = read_card(card);
		CHECK_FALSE(result.script.has_value());
		REQUIRE(result.diagnostics.size() == 1);
		CHECK(result.diagnostics.front().path == "<test>.effects[0].condition");
	}
	SUBCASE("拒绝非法输入以及作用域外引用")
	{
		SUBCASE("输入必须是数组")
		{
			inputs = true;
		}
		SUBCASE("未知输入类型")
		{
			inputs[0]["type"] = "unknown";
		}
		SUBCASE("缺少绑定")
		{
			inputs[0].erase("bind");
		}
		SUBCASE("空绑定")
		{
			inputs[0]["bind"] = "";
		}
		SUBCASE("同一手续重复绑定")
		{
			const auto duplicate = inputs.at(0);
			inputs.push_back(duplicate);
		}
		SUBCASE("未知参数")
		{
			inputs[0]["unknown"] = true;
		}
		SUBCASE("缺少参数")
		{
			inputs[0].erase("max");
		}
		SUBCASE("玩家范围为空")
		{
			inputs[0]["players"] = nlohmann::json::array();
		}
		SUBCASE("区域为空")
		{
			inputs[0]["zones"] = nlohmann::json::array();
		}
		SUBCASE("负数")
		{
			inputs[0]["min"] = -1;
		}
		SUBCASE("范围倒置")
		{
			inputs[0]["max"] = 0;
		}
		SUBCASE("筛选必须返回布尔值")
		{
			inputs[0]["filter"] = {{"call", "$"}};
		}
		SUBCASE("候选只在筛选内可用")
		{
			inputs[0]["min"] = {{"call", "$"}};
		}
		SUBCASE("输入不能引用自身")
		{
			inputs[0]["min"] = nlohmann::json::parse(R"({"call":"group_size","args":{"group":{"var":"chosen"}}})");
		}
		SUBCASE("输入不能前向引用")
		{
			auto later = inputs.at(0);
			later["bind"] = "later";
			inputs.push_back(later);
			inputs[0]["min"] = nlohmann::json::parse(R"({"call":"group_size","args":{"group":{"var":"later"}}})");
		}
		SUBCASE("条件先于输入求值")
		{
			rule["condition"] = nlohmann::json::parse(R"({"eq":[{"var":"chosen"},{"var":"chosen"}]})");
		}
		SUBCASE("绑定不能泄漏至其他路线")
		{
			effect["cost"] = rule["cost"];
		}
		const auto result = read_card(card);
		CHECK_FALSE(result.script.has_value());
		CHECK_FALSE(result.diagnostics.empty());
	}
	SUBCASE("主动特召支付分支不得重新询问选卡")
	{
		effect["cost"] = nlohmann::json::parse(R"([{"if":true,"then":[
			{"call":"pick_cost","args":{"players":["SELF"],"zones":["HAND"],"min":1,"max":1},"bind":"chosen"}
		]}])");
		const auto result = read_card(card);
		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "declare special summon selections in inputs"));
	}
}

TEST_CASE("content::CardReaderJson reads bundled cards")
{
	const std::filesystem::path directory{CG_CARDS_DIR};
	REQUIRE(std::filesystem::is_directory(directory));

	auto count = 0;
	for (const auto& entry: std::filesystem::directory_iterator{directory})
	{
		if (!entry.is_regular_file() || entry.path().extension() != ".json")
		{
			continue;
		}

		count += 1;

		std::ifstream stream{entry.path(), std::ios::binary};
		REQUIRE(stream.good());

		std::stringstream buffer{};
		buffer << stream.rdbuf();

		const auto json = nlohmann::json::parse(buffer.str());
		const auto result = read_card(json);

		INFO(entry.path().filename().string());
		for (const auto& [path, message]: result.diagnostics)
		{
			INFO(path << ": " << message);
		}

		CHECK(result.script.has_value());
	}

	CHECK(count > 0);
}

TEST_CASE("content::CardReaderJson supports the $ candidate primitive in scoped expressions")
{
	constexpr std::string_view candidate{R"({"call":"$"})"};

	SUBCASE("$ inside a filter")
	{
		const auto card = make_card(
			filter_with(std::format(R"({{"call":"is_card_type","args":{{"card":{},"card_type":"SPELL"}}}})", candidate)),
			default_effect
		);
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("nested filters use the innermost candidate")
	{
		const auto card = make_card(
			filter_with(
				std::format(
					R"({{"call":"exists_matching","args":{{"players":["OPPONENT"],"zones":["MONSTER"],"min":1,"filter":{{"call":"is_card_type","args":{{"card":{},"card_type":"MONSTER"}}}}}}}})",
					candidate
				)
			),
			default_effect
		);
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("$ inside a comparison")
	{
		const auto card = make_card(
			filter_with(std::format(R"({{"le":[{{"call":"origin_attack","args":{{"card":{}}}}},1500]}})", candidate)),
			default_effect
		);
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("$ inside apply_to")
	{
		const auto card = nlohmann::json::parse(std::format(
			R"({{"identity":{{"spell":{{"tags":["FIELD"]}}}},"effects":[{{"type":"static","apply_to":{{"call":"is_card_type","args":{{"card":{},"card_type":"MONSTER"}}}},"modifiers":[{{"call":"add_attribute","args":{{"attribute":"DARK"}}}}]}}]}})",
			candidate
		));
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}
}

TEST_CASE("content::DSL 发动条件和作用域错误在加载时报告")
{
	for (const std::string_view condition: {"1", R"({"call":"event_card"})", R"({"call":"is_face_up","args":{"card":{"call":"$"}}})", R"({"eq":[1,true]})"})
	{
		CAPTURE(condition);
		const auto result = read_card(make_card(condition, default_effect));
		CHECK_FALSE(result.script.has_value());
		CHECK_FALSE(result.diagnostics.empty());
	}
}

TEST_CASE("content::ENV 状态名按 UTF-8 字节生成固定的 64 位键")
{
	CHECK(dsl::StateKey::of("状态").raw() == 0x61439248cbf4b723ull);
}

TEST_CASE("content::ENV 状态读写必须匹配本卡声明的作用域")
{
	auto card = make_card(R"({"call":"has_state","args":{"card":{"call":"this_card"},"key":"guard"}})", default_effect);
	CHECK(contains_message(read_card(card).diagnostics, "undeclared state"));
	card["states"]["guard"] = {{"scope", "PLAYER"}, {"lifetime", "MANUAL"}};
	CHECK(contains_message(read_card(card).diagnostics, "wrong scope"));
	card["states"]["guard"]["scope"] = "CARD";
	CHECK(read_card(card).script.has_value());
	card["effects"][0]["effect"] = nlohmann::json::parse(R"([{"call":"set_player_state","args":{"player":"SELF","key":"guard","value":1}}])");
	CHECK(contains_message(read_card(card).diagnostics, "wrong scope"));
	card["states"]["guard"]["scope"] = "PLAYER";
	card["effects"][0]["condition"] = true;
	CHECK(read_card(card).script.has_value());
	card["states"]["guard"]["lifetime"] = "FACE_UP_ONLY";
	CHECK_FALSE(read_card(card).script.has_value());
}

TEST_CASE("content::CardReaderJson omits args only for zero-parameter primitives")
{
	SUBCASE("zero-parameter statement may omit args")
	{
		const auto card = make_card("true", R"([{"call":"negate_activation"}])");
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("statement with parameters still requires args")
	{
		const auto card = make_card("true", R"([{"call":"destroy"}])");
		const auto result = read_card(card);

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "must explicitly specify the parameter list"));
	}
}

TEST_CASE("dsl::speed_of matches the official classification")
{
	using domain::CardType;
	using domain::CardSubtype;
	using domain::EffectSpeed;
	using dsl::ActivationKind;
	using dsl::CardActivation;
	using dsl::Ignition;
	using dsl::Quick;
	using dsl::Trigger;

	CHECK(dsl::speed_of(CardType::MONSTER, {}, ActivationKind{Ignition{}}) == EffectSpeed::NORMAL);
	CHECK(dsl::speed_of(CardType::MONSTER, {}, ActivationKind{Trigger{}}) == EffectSpeed::NORMAL);
	CHECK(dsl::speed_of(CardType::MONSTER, {}, ActivationKind{Quick{}}) == EffectSpeed::QUICK);
	CHECK(dsl::speed_of(CardType::MONSTER, {}, ActivationKind{CardActivation{}}) == EffectSpeed::NONE);

	CHECK(dsl::speed_of(CardType::SPELL, {}, ActivationKind{CardActivation{}}) == EffectSpeed::NORMAL);
	CHECK(dsl::speed_of(CardType::SPELL, {CardSubtype::QUICK_PLAY}, ActivationKind{CardActivation{}}) == EffectSpeed::QUICK);

	CHECK(dsl::speed_of(CardType::TRAP, {}, ActivationKind{CardActivation{}}) == EffectSpeed::QUICK);
	CHECK(dsl::speed_of(CardType::TRAP, {CardSubtype::COUNTER}, ActivationKind{CardActivation{}}) == EffectSpeed::COUNTER);

	CHECK(domain::is_fast_effect(EffectSpeed::QUICK));
	CHECK(domain::is_fast_effect(EffectSpeed::COUNTER));
	CHECK_FALSE(domain::is_fast_effect(EffectSpeed::NORMAL));
	CHECK_FALSE(domain::is_fast_effect(EffectSpeed::NONE));
}

TEST_CASE("content::CardReaderJson 拒绝绑定没有返回值的动作")
{
	const auto result = read_card(make_card("true", R"([{"call":"recover_life","args":{"players":["SELF"],"amount":100},"bind":"amount"}])"));
	CHECK_FALSE(result.script.has_value());
	CHECK(contains_message(result.diagnostics, "void"));
}

TEST_CASE("content::CardReaderJson enforces statement phases")
{
	const auto make_activated = [](const std::string_view cost, const std::string_view target, const std::string_view effect) noexcept -> nlohmann::json
	{
		const auto card = std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"cost":{},"target":{},"effect":{}}}]}})",
			cost,
			target,
			effect
		);

		return nlohmann::json::parse(card);
	};

	constexpr std::string_view destroy_call{R"([{"call":"destroy","args":{"cards":{"call":"find_cards","args":{"players":["OPPONENT"],"zones":["MONSTER"]}},"reason":"EFFECT"}}])"};
	constexpr std::string_view target_call{R"([{"call":"pick_target","args":{"players":["OPPONENT"],"zones":["MONSTER"],"min":1,"max":1}}])"};

	SUBCASE("resolve action in cost")
	{
		const auto result = read_card(make_activated(destroy_call, "[]", "[]"));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not usable in the `COST` phase"));
	}

	SUBCASE("targeting in cost")
	{
		const auto result = read_card(make_activated(target_call, "[]", "[]"));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not usable in the `COST` phase"));
	}

	SUBCASE("resolve action in target")
	{
		const auto result = read_card(make_activated("[]", destroy_call, "[]"));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not usable in the `TARGET` phase"));
	}

	SUBCASE("targeting in effect")
	{
		const auto result = read_card(make_activated("[]", "[]", target_call));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not usable in the `RESOLVE` phase"));
	}

	SUBCASE("resolve action in effect")
	{
		const auto result = read_card(make_activated("[]", "[]", destroy_call));

		CHECK(result.script.has_value());
	}
}

TEST_CASE("content::CardReaderJson D2 效果特殊召唤必须提供非空的表侧表示集合")
{
	auto card = make_card(
		R"({"call":"has_free_main_monster_zone"})",
		R"([{"call":"special_summon","args":{"card":{"call":"this_card"},"method":"EFFECT_SPECIAL","positions":["FACE_UP_DEFENSE"]}}])"
	);
	auto& args = card["effects"][0]["effect"][0]["args"];
	CHECK(read_card(card).script.has_value());
	args["positions"] = nlohmann::json::array();
	CHECK(contains_message(read_card(card).diagnostics, "face-up"));
	args["positions"] = {"FACE_UP_ATTACK", "FACE_DOWN_DEFENSE"};
	CHECK(contains_message(read_card(card).diagnostics, "face-up"));
	args.erase("positions");
	args["position"] = "FACE_UP_ATTACK";
	CHECK_FALSE(read_card(card).script.has_value());
}

TEST_CASE("content::CardReaderJson reads player scopes")
{
	SUBCASE("both players' monster zones")
	{
		const auto card = make_card(R"({"call":"exists_matching","args":{"players":["SELF","OPPONENT"],"zones":["MONSTER","EXTRA_MONSTER"],"min":1}})", default_effect);
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("old scalar player key is rejected")
	{
		const auto card = make_card(R"({"call":"exists_matching","args":{"player":"OPPONENT","zones":["MONSTER"],"min":1}})", default_effect);
		const auto result = read_card(card);

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "unknown parameter `player`"));
	}

	SUBCASE("pick_target accepts a scope and a filter")
	{
		const auto card =
				R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"target":[{"call":"pick_target","args":{"players":["SELF","OPPONENT"],"zones":["MONSTER"],"min":1,"max":1,"filter":{"call":"is_card_type","args":{"card":{"call":"$"},"card_type":"MONSTER"}}},"bind":"target"}],"effect":[]}]})";
		const auto result = read_card(nlohmann::json::parse(card));

		CHECK(result.script.has_value());
	}
}

TEST_CASE("content::CardReaderJson reads activation timings")
{
	SUBCASE("timing without source is rejected")
	{
		const auto card = nlohmann::json::parse(
			R"({"identity":{"trap":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation","timing":"WHEN"},"effect":[]}]})"
		);
		const auto result = read_card(card);

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "require `source`"));
	}
}

TEST_CASE("content::CardReaderJson 身份必须恰好一种卡")
{
	SUBCASE("同时给出 monster 与 spell")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":8,"attack":3000},"spell":{}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "exactly one"));
	}

	SUBCASE("一种都不给")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "exactly one"));
	}

	SUBCASE("只给 monster")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"LIGHT","race":"DRAGON","level":8,"attack":3000,"defense":2500}},"effects":[]})"
		));

		CHECK(result.script.has_value());
	}
}

TEST_CASE("content::CardReaderJson 魔法/陷阱块不允许多余字段")
{
	const auto result = read_card(nlohmann::json::parse(
		R"({"identity":{"spell":{"foo":1}},"effects":[]})"
	));

	CHECK_FALSE(result.script.has_value());
	CHECK(contains_message(result.diagnostics, "unknown field"));
}

TEST_CASE("content::CardReaderJson 灵摆/连接自动带上标签且互斥")
{
	SUBCASE("有 pendulum 即自动带 PENDULUM")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000,"pendulum":{"left":5,"right":5}}},"effects":[]})"
		));

		REQUIRE(result.script.has_value());
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::PENDULUM));
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
		CHECK_FALSE(result.script->identity.subtypes.contains(domain::CardSubtype::LINK));
	}

	SUBCASE("有 link_marker 即自动带 LINK")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","attack":1000,"link_marker":["LEFT","RIGHT"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		REQUIRE(result.script.has_value());
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::LINK));
		CHECK_FALSE(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
	}

	SUBCASE("同时给出 pendulum 与 link_marker")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","attack":1000,"pendulum":{"left":5,"right":5},"link_marker":["LEFT"]}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "mutually exclusive"));
	}
}

TEST_CASE("content::CardReaderJson 通常/效果 与 怪兽/魔法/陷阱")
{
	SUBCASE("有效果的怪兽带 NORMAL")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["NORMAL"],"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "must not have `NORMAL` tag"));
	}

	SUBCASE("有效果的怪兽自动补 EFFECT")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		REQUIRE(result.script.has_value());
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::EFFECT));
		CHECK_FALSE(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
	}

	SUBCASE("没有效果的怪兽带 EFFECT")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["EFFECT"],"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "must not have `EFFECT` tag"));
	}

	SUBCASE("没有效果的怪兽自动补 NORMAL")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000}},"effects":[]})"
		));

		REQUIRE(result.script.has_value());
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
	}

	SUBCASE("没有效果的魔法卡")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "must be a monster"));
	}

	SUBCASE("有效果的魔法卡可以带 NORMAL(通常魔法)")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK(result.script.has_value());
	}
}

TEST_CASE("content::CardReaderJson 标签与事实双向一致")
{
	SUBCASE("有 PENDULUM 标签但缺 pendulum 数据")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["PENDULUM"],"attribute":"DARK","race":"SPELLCASTER","level":4,"attack":1000,"defense":1000}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "requires `pendulum` data"));
	}

	SUBCASE("有 LINK 标签但缺 link_marker 数据")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["LINK"],"attribute":"DARK","race":"CYBERSE","level":2,"attack":1000,"defense":1000}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "requires `link_marker` data"));
	}

	SUBCASE("PENDULUM 与 LINK 标签同时出现")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["PENDULUM","LINK"],"attribute":"DARK","race":"CYBERSE","attack":1000,"pendulum":{"left":5,"right":5},"link_marker":["LEFT"]}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
	}
}

TEST_CASE("content::CardReaderJson 标签与卡种类是否匹配")
{
	SUBCASE("魔法卡带怪兽专属标签(FUSION)")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"spell":{"tags":["FUSION"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not allowed for this card kind"));
	}

	SUBCASE("陷阱卡带魔法专属标签(QUICK_PLAY)")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"trap":{"tags":["QUICK_PLAY"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not allowed for this card kind"));
	}

	SUBCASE("怪兽卡带魔法/陷阱专属标签(CONTINUOUS)")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["CONTINUOUS"],"attribute":"DARK","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "not allowed for this card kind"));
	}

	SUBCASE("怪兽卡同时带 NORMAL 与 EFFECT")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"tags":["NORMAL","EFFECT"],"attribute":"DARK","race":"DRAGON","level":4,"attack":1000,"defense":1000}},"effects":[]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "mutually exclusive"));
	}

	SUBCASE("魔法卡同时带 NORMAL 与 FIELD")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"spell":{"tags":["NORMAL","FIELD"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "mutually exclusive"));
	}
}

TEST_CASE("dsl::Xyz 取除仅允许作为无对象效果的独立顶层代价")
{
	auto card = nlohmann::json::parse(R"({
		"identity":{"monster":{"tags":["XYZ"],"attribute":"LIGHT","race":"MACHINE","level":6,"attack":2100,"defense":1600}},
		"effects":[{"type":"activated","activation":{"mode":"quick"},"zones":["MONSTER","EXTRA_MONSTER"],
		"cost":[{"call":"detach_overlay"}],"condition":{"call":"chain_activation_is_negatable"},
			"effect":[{"call":"negate_activation_and_destroy"}]}]
	})");
	REQUIRE(read_card(card).script);
	auto& effect = card["effects"][0];
	const auto detach = effect["cost"][0];
	SUBCASE("重复支付")
	{
		effect["cost"].push_back(detach);
	}
	SUBCASE("混合代价")
	{
		effect["cost"].push_back({{"call", "pay_half_life"}});
	}
	SUBCASE("取对象")
	{
		effect["target"] = nlohmann::json::parse(R"([{"guard":true}])");
	}
	SUBCASE("嵌套支付")
	{
		effect["cost"] = nlohmann::json::parse(R"([{"if":true,"then":[{"call":"detach_overlay"}]}])");
	}
	SUBCASE("结算时取除")
	{
		effect["effect"][0] = detach;
	}
	const auto result = read_card(card);
	CHECK_FALSE(result.script);
	CHECK(contains_message(result.diagnostics, "detach_overlay"));
}

TEST_CASE("dsl::Synchro 调整和非调整分别筛选,非调整数量范围由手续声明")
{
	auto json = nlohmann::json::parse(R"({
		"identity":{"monster":{"tags":["SYNCHRO"],"attribute":"WIND","race":"DRAGON","level":8,"attack":2500,"defense":2000}},
		"summons":[{"method":"synchro","tuner":true,"non_tuner":{"call":"is_level","args":{"card":{"call":"$"},"level":6}}}]
	})");
	const auto defaults = read_card(json);
	REQUIRE(defaults.script);
	const auto& procedure = std::get<dsl::SynchroProcedure>(defaults.script->summons.front());
	CHECK(procedure.min_non_tuners == 1);
	CHECK_FALSE(procedure.max_non_tuners);
	auto& input = json["summons"][0];
	input["min_non_tuners"] = 2u;
	input["max_non_tuners"] = 2u;
	REQUIRE(read_card(json).script);
	for (const auto& [key, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"min_non_tuners", 0u}, {"max_non_tuners", 1u}, {"min_non_tuners", -1}, {"max_non_tuners", 256u},
			     {"tuner", 1u}, {"non_tuner", 3u}, {"count", 1u}})
	{
		CAPTURE(key);
		CAPTURE(value);
		auto invalid = json;
		invalid["summons"][0][key] = value;
		CHECK_FALSE(read_card(invalid).script);
	}
	json["identity"]["monster"]["tags"] = {"XYZ"};
	CHECK_FALSE(read_card(json).script);
}

TEST_CASE("dsl::Xyz 两类手续独立,拒绝未指定、越界、混用及目标不匹配")
{
	auto json = nlohmann::json::parse(R"({
		"identity":{"monster":{"tags":["XYZ"],"attribute":"LIGHT","race":"MACHINE","level":6,"attack":2100,"defense":1600}},
		"summons":[{"method":"xyz","level":6,"count":3,"material":true},{"method":"xyz_overlay","material":true,"once_per_turn":true}]
	})");
	const auto read = read_card(json);
	REQUIRE(read.script);
	CHECK_FALSE(dsl::limited_per_turn(read.script->summons[0]));
	CHECK(dsl::limited_per_turn(read.script->summons[1]));
	for (const auto key: {"level", "count", "material"})
	{
		auto invalid = json;
		invalid["summons"][0].erase(key);
		CHECK_FALSE(read_card(invalid).script);
	}
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/0/count", 0u}, {"/0/count", 256u}, {"/0/level", 0u}, {"/0/level", -1},
			     {"/0/once_per_turn", false}, {"/1/count", 1u}, {"/1/level", 5u}, {"/1/once_per_turn", 1u}, {"/1/material", 5u}})
	{
		auto invalid = json;
		invalid["summons"][nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(read_card(invalid).script);
	}
	json["identity"]["monster"]["tags"] = {"SYNCHRO"};
	CHECK_FALSE(read_card(json).script);
}

TEST_CASE("content::Link 箭头、张数和效果身份独立校验")
{
	const auto valid = nlohmann::json::parse(
		R"({"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","attack":2300,"link_marker":["TOP","BOTTOM_LEFT","BOTTOM_RIGHT"]}},"summons":[{"method":"link","material":true,"min_materials":2}],"effects":[{"type":"static","apply_to":false,"modifiers":[]}]})"
	);
	const auto read = read_card(valid);
	REQUIRE(read.script);
	CHECK(read.script->identity.subtypes.contains(domain::CardSubtype::EFFECT));
	CHECK(read.script->identity.subtypes.contains(domain::CardSubtype::LINK));
	const auto& link = std::get<dsl::LinkProcedure>(read.script->summons.front());
	CHECK(link.min_materials == 2);
	CHECK_FALSE(link.max_materials);
	for (const auto& [path, value]: std::vector<std::pair<std::string, nlohmann::json>>{
			     {"/identity/monster/level", "?"}, {"/identity/monster/defense", "?"},
			     {"/identity/monster/level", 3}, {"/identity/monster/level", "not-a-number"}, {"/identity/monster/defense", 0}, {"/identity/monster/link_marker", nlohmann::json::array()},
			     {"/identity/monster/link_marker/1", "TOP"}, {"/identity/monster/link_marker/1", "UP"}, {"/identity/monster/tags", {"XYZ"}},
			     {"/identity/monster/tags", {"NORMAL"}}, {"/identity/monster/cannot_be_link_material", 1},
			     {"/summons/0/min_materials", 0}, {"/summons/0/min_materials", 4}, {"/summons/0/max_materials", 1},
			     {"/summons/0/max_materials", 4}, {"/summons/0/count", 2}, {"/summons/0/material", 2}})
	{
		CAPTURE(path);
		auto invalid = valid;
		invalid[nlohmann::json::json_pointer{path}] = value;
		CHECK_FALSE(read_card(invalid).script);
	}
	auto missing = valid;
	missing["summons"][0].erase("min_materials");
	CHECK_FALSE(read_card(missing).script);
	auto normal = valid;
	normal.erase("effects");
	const auto result = read_card(normal);
	REQUIRE(result.script);
	CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
	normal["identity"]["monster"]["tags"] = {"EFFECT"};
	CHECK_FALSE(read_card(normal).script);
}

TEST_CASE("content::印刷问号只允许用于攻守，等级和阶级保持确定数值")
{
	const auto valid = nlohmann::json::parse(
		R"({"identity":{"monster":{"tags":["XYZ"],"attribute":"LIGHT","race":"DRAGON","level":0,"attack":0,"defense":"?"}}})"
	);
	const auto parsed = read_card(valid);
	REQUIRE(parsed.script);
	using Monster = dsl::CardIdentity::Monster;
	const auto& monster = std::get<Monster>(parsed.script->identity.kind);
	REQUIRE(monster.xyz());
	CHECK(monster.xyz()->rank == domain::LevelRank{0});
	CHECK(std::holds_alternative<dsl::CardIdentity::Unknown>(monster.xyz()->defense));
	CHECK(std::get<domain::AttackDefense>(monster.attack) == domain::AttackDefense{0});
	auto xyz_pendulum = valid;
	xyz_pendulum["identity"]["monster"]["pendulum"] = {{"left", 4u}, {"right", 4u}};
	const auto combined = read_card(xyz_pendulum);
	REQUIRE(combined.script.has_value());
	const auto& combined_monster = std::get<Monster>(combined.script->identity.kind);
	REQUIRE(combined_monster.xyz());
	CHECK(combined_monster.xyz()->rank == domain::LevelRank{0});
	REQUIRE(combined_monster.pendulum_scale());
	CHECK(combined_monster.pendulum_scale()->left == domain::PendulumScale{4});
	CHECK(combined.script->identity.subtypes.contains(domain::CardSubtype::PENDULUM));
	for (const auto key: {"attack", "defense"})
	{
		CAPTURE(key);
		auto invalid = valid;
		auto& data = invalid["identity"]["monster"];
		data.erase(key);
		CHECK_FALSE(read_card(invalid).script);
		for (const auto& value: nlohmann::json::parse(R"([null,false,"0","??",-2,1.5,2147483648])"))
		{
			CAPTURE(value);
			data[key] = value;
			CHECK_FALSE(read_card(invalid).script);
		}
	}
	auto zero = valid;
	zero["identity"]["monster"]["level"] = 0u;
	CHECK(read_card(zero).script);
	zero["identity"]["monster"].erase("tags");
	CHECK_FALSE(read_card(zero).script);

	auto unknown_rank = valid;
	unknown_rank["identity"]["monster"]["level"] = "?";
	CHECK_FALSE(read_card(unknown_rank).script);
	auto invalid = valid;
	invalid["effects"] = nlohmann::json::parse(R"([{"type":"static","apply_to":true,"modifiers":[{"call":"set_base_numeric_property","args":{"property":"LEVEL","value":1}}]}])");
	CHECK_FALSE(read_card(invalid).script);
}

TEST_CASE("dsl::Link 效果后连接只允许查询发动条件和提交独立的来源必选请求")
{
	auto card = nlohmann::json::parse(R"({
		"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","attack":800,"link_marker":["BOTTOM_LEFT","BOTTOM_RIGHT"]}},
		"summons":[{"method":"link","material":true,"min_materials":2}],
		"effects":[{"type":"activated","activation":{"mode":"quick"},"zones":["MONSTER","EXTRA_MONSTER"],
			"condition":{"call":"can_link_summon","args":{"required_material":{"call":"this_card"}}},
			"effect":[{"call":"link_summon_after_resolution","args":{"required_material":{"call":"this_card"}}}]}]
	})");
	REQUIRE(read_card(card).script);
	auto& effect = card["effects"][0];
	auto& body = effect["effect"];
	SUBCASE("递归查询")
	{
		card["summons"][0]["material"] = effect["condition"];
	}
	SUBCASE("查询指定其他素材")
	{
		effect["condition"]["args"]["required_material"]["call"] = "event_card";
	}
	SUBCASE("处理指定其他素材")
	{
		body[0]["args"]["required_material"]["call"] = "event_card";
	}
	SUBCASE("代价")
	{
		effect["cost"] = body;
	}
	SUBCASE("后续处理")
	{
		body.push_back({{"call", "pay_half_life"}});
	}
	SUBCASE("嵌套处理")
	{
		body = nlohmann::json::array({{{"if", true}, {"then", body}}});
	}
	CHECK_FALSE(read_card(card).script);
}

TEST_CASE("dsl::Xyz 效果后超量无必选来源,只允许查询发动条件和独立处理")
{
	auto card = nlohmann::json::parse(R"({
		"identity":{"trap":{"tags":["NORMAL"]}},
		"effects":[{"type":"activated","activation":{"mode":"activation"},
			"condition":{"call":"can_xyz_summon"},"effect":[{"call":"xyz_summon_after_resolution"}]}]
	})");
	REQUIRE(read_card(card).script);
	auto& effect = card["effects"][0];
	auto& body = effect["effect"];
	SUBCASE("多余的必选来源")
	{
		effect["condition"]["args"]["required_material"] = {{"call", "this_card"}};
	}
	SUBCASE("代价")
	{
		effect["cost"] = body;
	}
	SUBCASE("后续处理")
	{
		body.push_back({{"call", "pay_half_life"}});
	}
	SUBCASE("嵌套处理")
	{
		body = nlohmann::json::array({{{"if", true}, {"then", body}}});
	}
	SUBCASE("素材不能递归试算")
	{
		card["identity"] = nlohmann::json::parse(R"({"monster":{"tags":["XYZ"],"attribute":"LIGHT","race":"MACHINE","level":6,"attack":2100,"defense":1600}})");
		card["summons"] = nlohmann::json::parse(R"([{"method":"xyz","level":6,"count":3,"material":{"call":"can_xyz_summon"}}])");
		card.erase("effects");
	}
	CHECK_FALSE(read_card(card).script);
}
