#pragma once

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/effect.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/content/card_reader_json.hpp>
#include <cg/content/state_registry.hpp>
#include <cg/content/card_library.hpp>
#include <cg/content/types.hpp>

#include "../support.hpp"

#include <nlohmann/json.hpp>
#include <doctest/doctest.h>

namespace cg::test::execution_tests
{
	inline const content::Environment inline_environment{};
	inline std::mt19937_64 g_random{123456789};

	[[nodiscard]] constexpr auto raigeki_card_code() noexcept -> domain::CardCode
	{
		return domain::CardCode{12580477};
	}

	[[nodiscard]] inline auto read_card_script(const std::string_view file) -> std::optional<dsl::CardScript>
	{
		const std::ifstream stream{std::filesystem::path{CG_CARDS_DIR} / file, std::ios::binary};
		if (!stream.good())
		{
			return std::nullopt;
		}

		std::stringstream buffer{};
		buffer << stream.rdbuf();

		content::CardReaderJson reader{inline_environment.vocabulary};
		return reader.read_card_script(raigeki_card_code(), nlohmann::json::parse(buffer.str()), file);
	}

	// 直接从内联 JSON 读出一张卡的脚本(不经过磁盘)
	[[nodiscard]] inline auto read_inline_script(const domain::CardCode code, const std::string_view text, content::Diagnostics* diagnostics = nullptr) -> std::optional<dsl::CardScript>
	{
		content::CardReaderJson reader{inline_environment.vocabulary};
		auto script = reader.read_card_script(code, nlohmann::json::parse(text), "<inline>");
		if (diagnostics)
		{
			*diagnostics = reader.take_diagnostics();
		}
		return script;
	}

	// 一个在 SPECIAL_SUMMON_SUCCESS 时点发动的怪兽脚本
	[[nodiscard]] inline auto trigger_monster(const std::string_view effect, const bool optional) -> std::string
	{
		return std::format(
			R"({{"identity":{{"monster":{{"tags":["EFFECT"],"attribute":"EARTH","race":"DRAGON","level":4,"attack":1000,"defense":1000}}}},"effects":[{{"type":"activated","activation":{{"mode":"trigger","source":[{{"event":"SPECIAL_SUMMON_SUCCESS"}}],"optional":{}}},"effect":[{}]}}]}})",
			optional ? "true" : "false",
			effect
		);
	}

	[[nodiscard]] inline auto first_activated(const dsl::CardScript& script) noexcept -> const dsl::ActivatedEffect*
	{
		if (script.effects.empty())
		{
			return nullptr;
		}

		return std::get_if<dsl::ActivatedEffect>(&script.effects.front().body);
	}

	[[nodiscard]] inline auto monster_kind() noexcept -> dsl::CardIdentity::Kind
	{
		return dsl::CardIdentity::Monster
		{
				.attribute = domain::Attribute::EARTH,
				.race = domain::Race::DRAGON,
				.attack = dsl::CardIdentity::PrintedValue<domain::AttackDefense>{domain::AttackDefense{1000}},
				.cannot_be_link_material = false,
				.character = dsl::CardIdentity::Monster::LeveledMonster
				{
						.level = domain::LevelRank{4},
						.defense = domain::AttackDefense{1000},
						.pendulum_scale = std::nullopt,
				},
		};
	}
}
