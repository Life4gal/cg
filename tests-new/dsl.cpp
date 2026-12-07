#include <fstream>

#include <cg/dsl/script.hpp>
#include <cg/dsl/types.hpp>
#include <cg/dsl/vocabulary.hpp>
#include <cg/dsl/json/reader.hpp>

#include <doctest/doctest.h>

namespace
{
	using namespace cg;

	const dsl::TypeRegistry g_types{};
	const dsl::Vocabulary g_vocabulary{g_types};
	dsl::json::Reader g_reader{g_types, g_vocabulary};

	class ReadResult
	{
	public:
		std::optional<dsl::CardScript> script;
		dsl::Diagnostics diagnostics;
	};

	[[nodiscard]] auto read_card(const nlohmann::json& json) -> ReadResult
	{
		auto script = g_reader.read_card_script(domain::CardCode{0}, json, "<test>");

		return {.script = std::move(script), .diagnostics = g_reader.take_diagnostics()};
	}

	[[nodiscard]] auto make_card(const std::string_view condition, const std::string_view effect) -> nlohmann::json
	{
		const auto text = std::format(
			R"({{"identity":{{"spell":{{}},"subtypes":["NORMAL"]}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"condition":{},"effect":{}}}]}})",
			condition,
			effect
		);

		return nlohmann::json::parse(text);
	}

	[[nodiscard]] auto filter_with(const std::string_view filter) -> std::string
	{
		return std::format(R"({{"call":"exists_matching","args":{{"players":["OPPONENT"],"zones":["MONSTER"],"min":1,"filter":{}}}}})", filter);
	}

	[[nodiscard]] auto contains_message(const dsl::Diagnostics& diagnostics, const std::string_view text) -> bool
	{
		return std::ranges::any_of(
			diagnostics,
			[&](const dsl::Diagnostic& diagnostic) noexcept -> bool
			{
				return diagnostic.message.find(text) != std::string::npos;
			}
		);
	}

	constexpr std::string_view default_effect{R"([{"call":"destroy","args":{"cards":{"call":"find_cards","args":{"players":["OPPONENT"],"zones":["MONSTER"]}},"reason":"EFFECT"}}])"};
}

TEST_CASE("dsl::Vocabulary is consistent")
{
	CHECK_FALSE(g_vocabulary.empty());
	CHECK(g_vocabulary.validate(g_types).empty());
}

TEST_CASE("dsl::json::Reader reads bundled cards")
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

TEST_CASE("dsl::json::Reader supports the $ candidate primitive in scoped expressions")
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
			filter_with(std::format(R"({{"le":[{{"call":"attack","args":{{"card":{}}}}},1500]}})", candidate)),
			default_effect
		);
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}

	SUBCASE("$ inside apply_to")
	{
		const auto card = nlohmann::json::parse(std::format(
			R"({{"identity":{{"spell":{{}},"subtypes":["FIELD"]}},"effects":[{{"type":"static","apply_to":{{"call":"is_card_type","args":{{"card":{},"card_type":"MONSTER"}}}},"modifiers":[{{"call":"add_attribute","args":{{"attribute":"DARK"}}}}]}}]}})",
			candidate
		));
		const auto result = read_card(card);

		CHECK(result.script.has_value());
	}
}

TEST_CASE("dsl::json::Reader omits args only for zero-parameter primitives")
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

TEST_CASE("dsl::json::Reader enforces statement phases")
{
	const auto make_activated = [](const std::string_view cost, const std::string_view target, const std::string_view effect) noexcept -> nlohmann::json
	{
		const auto card = std::format(
			R"({{"identity":{{"spell":{{}},"subtypes":["NORMAL"]}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"cost":{},"target":{},"effect":{}}}]}})",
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

TEST_CASE("dsl::json::Reader reads player scopes")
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
				R"({"identity":{"spell":{},"subtypes":["NORMAL"]},"effects":[{"type":"activated","activation":{"mode":"activation"},"target":[{"call":"pick_target","args":{"players":["SELF","OPPONENT"],"zones":["MONSTER"],"min":1,"max":1,"filter":{"call":"is_card_type","args":{"card":{"call":"$"},"card_type":"MONSTER"}}},"bind":"target"}],"effect":[]}]})";
		const auto result = read_card(nlohmann::json::parse(card));

		CHECK(result.script.has_value());
	}
}

TEST_CASE("dsl::json::Reader reads activation timings")
{
	SUBCASE("timing without source is rejected")
	{
		const auto card = nlohmann::json::parse(
			R"({"identity":{"trap":{},"subtypes":["NORMAL"]},"effects":[{"type":"activated","activation":{"mode":"activation","timing":"WHEN"},"effect":[]}]})"
		);
		const auto result = read_card(card);

		CHECK_FALSE(result.script.has_value());
		CHECK(contains_message(result.diagnostics, "require `source`"));
	}
}

TEST_CASE("dsl::json::Reader 身份必须恰好一种卡")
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
			R"({"identity":{"subtypes":["NORMAL"]},"effects":[]})"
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

TEST_CASE("dsl::json::Reader 魔法/陷阱块不允许多余字段")
{
	const auto result = read_card(nlohmann::json::parse(
		R"({"identity":{"spell":{"foo":1}},"effects":[]})"
	));

	CHECK_FALSE(result.script.has_value());
	CHECK(contains_message(result.diagnostics, "unknown field"));
}
