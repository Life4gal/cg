#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <vector>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/content/card_set.hpp>
#include <cg/content/card_library.hpp>

#include "support.hpp"

#include <doctest/doctest.h>

namespace
{
	using namespace cg;
	using namespace cg::test;

	std::mt19937_64 g_random{987654321};

	// 测试用选择器:总是取候选中的前若干个

	// 一个最小对局状态:双方各有一张怪兽/一张盖放魔陷/手牌/墓地/卡组
	// - 用真实卡密填充,避免"身份未知"断言把测试结果污染成崩溃
	class World
	{
	public:
		state::State state{};
		TestSelector selector{};

		explicit World(const domain::CardCode code)
		{
			state::Modify modify{state};

			for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
			{
				modify.set_life_points(player, 8000);

				auto& deck_card = state.create_card(player, code);
				modify.place(deck_card, player, domain::DeckPlacement{});

				auto& hand_card = state.create_card(player, code);
				modify.move_to_hand(modify.acquire(hand_card), {domain::Reason::RULE});

				auto& grave_card = state.create_card(player, code);
				modify.move_to_graveyard(modify.acquire(grave_card), {domain::Reason::RULE});

				auto& monster = state.create_card(player, code);
				modify.place(
					monster,
					player,
					domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK}
				);

				auto& spell = state.create_card(player, code);
				modify.place(
					spell,
					player,
					domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE}
				);
			}

			modify.set_turn_id(domain::TurnId{3});
		}

		[[nodiscard]] auto place_source(const domain::CardCode code, const domain::Zone zone) -> state::CardInstance&
		{
			state::Modify modify{state};

			auto& source = state.create_card(domain::Player::FIRST, code);

			switch (zone)
			{
				case domain::Zone::HAND:
					modify.move_to_hand(source, {domain::Reason::RULE});
					break;
				case domain::Zone::MONSTER:
					modify.place(
						source,
						domain::Player::FIRST,
						domain::MonsterPlacement{.column = domain::FieldColumn::C3, .position = domain::Position::FACE_UP_ATTACK}
					);
					break;
				default:
					modify.move_to_graveyard(source, {domain::Reason::RULE});
					break;
			}

			return source;
		}
	};

	// cards-new下所有卡密
	[[nodiscard]] auto list_card_codes() -> std::vector<domain::CardCode>
	{
		std::vector<domain::CardCode> codes{};

		for (const auto& entry: std::filesystem::directory_iterator{CG_CARDS_NEW_DIR})
		{
			if (!entry.is_regular_file() || entry.path().extension() != ".json")
			{
				continue;
			}

			codes.push_back(domain::CardCode{static_cast<std::uint32_t>(std::stoul(entry.path().stem().string()))});
		}

		std::ranges::sort(codes);

		return codes;
	}
}

TEST_CASE("判定不改变状态:遍历 cards-new 的全部激活效果")
{
	const auto codes = list_card_codes();
	REQUIRE(!codes.empty());

	const test::RootsGuard guard{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};

	const auto built = content::CardLibrary::instance().build(codes);
	REQUIRE(built.has_value());

	const auto& card_set = *built;
	REQUIRE(!card_set.empty());

	std::size_t checked{0};

	for (const auto& definition: card_set.definitions() | std::views::values)
	{
		for (const auto& effect: definition->script.effects)
		{
			const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);
			if (activated == nullptr)
			{
				continue;
			}

			// 让来源卡分别位于手牌/场上/墓地,尽量覆盖不同发动区域
			for (const auto zone: {domain::Zone::HAND, domain::Zone::MONSTER, domain::Zone::GRAVEYARD})
			{
				World world{definition->code};
				auto& source = world.place_source(definition->code, zone);

				execution::Interpreter interpreter{world.state, g_random, world.selector};
				interpreter.set_card_set(card_set);

				execution::Context context{domain::Player::FIRST, source};
				context.mode = execution::InvokeMode::DRY_RUN;

				const auto before = world.state.hash();

				const auto result = interpreter.execute(*activated, context);
				std::ignore = result;

				INFO("code=" << static_cast<std::uint32_t>(definition->code) << " zone=" << static_cast<int>(zone));
				CHECK(world.state.hash() == before);

				checked += 1;
			}
		}
	}

	MESSAGE("dry-run 覆盖效果数: " << checked);
	CHECK(checked > 0);
}
