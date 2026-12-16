#include <fstream>

#include <cg/content/vocabulary.hpp>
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

TEST_CASE("content::CardReaderJson reads bundled cards")
{
	const std::filesystem::path directory{CG_CARDS_NEW_DIR};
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
			R"({"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","level":2,"attack":1000,"defense":1000,"link_marker":["LEFT","RIGHT"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})"
		));

		REQUIRE(result.script.has_value());
		CHECK(result.script->identity.subtypes.contains(domain::CardSubtype::LINK));
		CHECK_FALSE(result.script->identity.subtypes.contains(domain::CardSubtype::NORMAL));
	}

	SUBCASE("同时给出 pendulum 与 link_marker")
	{
		const auto result = read_card(nlohmann::json::parse(
			R"({"identity":{"monster":{"attribute":"DARK","race":"CYBERSE","level":2,"attack":1000,"defense":1000,"pendulum":{"left":5,"right":5},"link_marker":["LEFT"]}},"effects":[]})"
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
			R"({"identity":{"monster":{"tags":["PENDULUM","LINK"],"attribute":"DARK","race":"CYBERSE","level":2,"attack":1000,"defense":1000,"pendulum":{"left":5,"right":5},"link_marker":["LEFT"]}},"effects":[]})"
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
