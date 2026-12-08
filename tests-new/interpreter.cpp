#include <algorithm>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <random>
#include <sstream>
#include <vector>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/card_state_resolver.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/content/card_reader_json.hpp>

#include <nlohmann/json.hpp>
#include <doctest/doctest.h>

namespace
{
	using namespace cg;

	auto& g_reader = content::CardReaderJson::instance();
	std::mt19937_64 g_random{123456789};

	// 测试用选择器:总是取候选中的前若干个
	class TestSelector final : public execution::Selector
	{
	public:
		[[nodiscard]] auto select_cards(
			domain::Player,
			const execution::Group& candidates,
			const std::size_t min,
			[[maybe_unused]] const std::size_t max
		) noexcept -> execution::Group override
		{
			execution::Group result;
			const auto count = std::min(min, candidates.size());
			auto it = candidates.begin();
			for (std::size_t i = 0; i < count; ++i)
			{
				result.push_back(*it);
				++it;
			}
			return result;
		}

		[[nodiscard]] auto select_monster_location(
			domain::Player,
			state::reference_slot_type,
			const std::span<const domain::MonsterLocation> candidates
		) noexcept -> std::optional<domain::MonsterLocation> override
		{
			return candidates.empty() ? std::nullopt : std::optional{candidates.front()};
		}

		[[nodiscard]] auto select_spell_trap_location(
			domain::Player,
			state::reference_slot_type,
			const std::span<const domain::SpellTrapLocation> candidates
		) noexcept -> std::optional<domain::SpellTrapLocation> override
		{
			return candidates.empty() ? std::nullopt : std::optional{candidates.front()};
		}

		[[nodiscard]] auto choose_triggers(const execution::TriggerDecision& decision) noexcept -> std::vector<std::size_t> override
		{
			std::vector<std::size_t> result;
			for (std::size_t i = 0; i < decision.candidates.size(); ++i)
			{
				result.push_back(i);
			}
			return result;
		}
	};

	// 卡牌身份池:生命周期内稳定,CardInstance 只持有裸指针
	class IdentityPool
	{
	private:
		std::deque<dsl::CardIdentity> identities_;

	public:
		auto make(const domain::CardCode code, dsl::CardIdentity::Kind kind, const utility::EnumMask<domain::CardSubtype> subtypes = {}) noexcept -> const dsl::CardIdentity&
		{
			identities_.emplace_back(code, kind, subtypes);
			return identities_.back();
		}
	};

	[[nodiscard]] constexpr auto raigeki_card_code() noexcept -> domain::CardCode
	{
		return domain::CardCode{12580477};
	}

	[[nodiscard]] auto read_card_script(const std::string_view file) -> std::optional<dsl::CardScript>
	{
		const std::ifstream stream{std::filesystem::path{CG_CARDS_NEW_DIR} / file, std::ios::binary};
		if (!stream.good())
		{
			return std::nullopt;
		}

		std::stringstream buffer{};
		buffer << stream.rdbuf();

		std::ignore = g_reader.take_diagnostics();
		return g_reader.read_card_script(raigeki_card_code(), nlohmann::json::parse(buffer.str()), file);
	}

	[[nodiscard]] auto monster_kind() noexcept -> dsl::CardIdentity::Kind
	{
		return dsl::CardIdentity::Monster
		{
				.attribute = domain::Attribute::EARTH,
				.race = domain::Race::DRAGON,
				.level = domain::LevelRank{4},
				.attack = domain::AttackDefense{1000},
				.defense = domain::AttackDefense{1000},
				.pendulum_scale = std::nullopt,
				.link_marker = std::nullopt,
		};
	}
}

TEST_CASE("execution::Interpreter resolves Raigeki on the new state")
{
	constexpr domain::CardCode raigeki_code{12580477};
	constexpr domain::CardCode monster_code{90000001};

	state::State world{};
	state::Modify modify{world};
	state::Query query{world};
	IdentityPool pool{};
	TestSelector selector{};

	const auto& monster_identity = pool.make(monster_code, monster_kind(), {domain::CardSubtype::NORMAL});

	const auto raigeki_script = read_card_script("12580477.json");
	REQUIRE(raigeki_script.has_value());
	REQUIRE(raigeki_script->effects.size() == 1);

	const auto* activated = std::get_if<dsl::ActivatedEffect>(&raigeki_script->effects[0].body);
	REQUIRE(activated != nullptr);

	auto& raigeki = world.create_card(domain::Player::FIRST, raigeki_code);
	auto& own_monster = world.create_card(domain::Player::FIRST, monster_code);
	auto& opponent_monster = world.create_card(domain::Player::SECOND, monster_code);

	modify.place(own_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});
	modify.place(opponent_monster, domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK});

	execution::Interpreter interpreter{world, g_random, selector};
	execution::Context context{domain::Player::FIRST, raigeki};

	CHECK(interpreter.execute(*activated, context));

	CHECK(state::zone_of(opponent_monster) == domain::Zone::GRAVEYARD);
	CHECK(state::zone_of(own_monster) == domain::Zone::MONSTER);
	CHECK(query.count_zone_card(domain::Player::SECOND, domain::Zone::GRAVEYARD) == 1);
	CHECK(query.count_zone_card(domain::Player::FIRST, domain::Zone::GRAVEYARD) == 0);
}
