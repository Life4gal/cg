#include "fixture.hpp"

using namespace cg;
using namespace cg::test;
using namespace cg::test::flow_tests;

TEST_CASE("flow::Duel D2 太古的白石在结束阶段逐张另开连锁")
{
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode alternative{38517737};
	constexpr domain::CardCode hole{53129443};
	constexpr domain::CardCode thunder{4178474};
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, alternative, hole, thunder});
	REQUIRE(cards.has_value());

	class StoneSelector final : public TestSelector
	{
	public:
		const flow::Duel* duel{};
		bool pass_first{};
		std::vector<domain::Player> offered{};
		std::vector<std::size_t> counts{};
		std::vector<domain::Player> summoned{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			const auto choices = decision.candidates;
			const auto stones = std::ranges::count_if(
				choices,
				[](const auto& choice) noexcept
				{
					return choice.effect.code == domain::CardCode{71039903};
				}
			);
			if (stones != 0)
			{
				CHECK(duel->turn().phase() == domain::Phase::END);
				CHECK(decision.length == 0);
				const auto entries = duel->expand(flow::CatalogAction::ACTIVATE);
				CHECK(std::ranges::count(entries, true, &flow::CatalogEntry::available) == stones);
				offered.push_back(decision.player);
				counts.push_back(static_cast<std::size_t>(stones));
				if (pass_first && offered.size() == 1)
				{
					return std::nullopt;
				}
			}
			if (duel->turn().phase() == domain::Phase::END && decision.length == 0 && !choices.empty())
			{
				const auto& choice = choices.back();
				CHECK(duel->can_activate(choice.source, choice.effect).has_value());
				return choices.size() - 1;
			}
			return std::nullopt;
		}

		[[nodiscard]] auto select_monster_location(const execution::MonsterLocationDecision& decision) noexcept -> std::optional<domain::MonsterLocation> override
		{
			CHECK(decision.card.instance().code() == domain::CardCode{89631139});
			summoned.push_back(decision.player);
			return TestSelector::select_monster_location(decision);
		}

		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			for (const auto card: decision.candidates)
			{
				if (state::zone_of(card) == domain::Zone::DECK)
				{
					CHECK(card.get().code() == domain::CardCode{89631139});
				}
			}
			return TestSelector::select_cards(decision);
		}
	};

	StoneSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 4;
	config.decks[0] = make_deck(10, dragon);
	config.decks[1] = make_deck(10, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	selector.duel = &duel;
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, first);
	const auto spell = *duel.handles().handle_of(hand.front());
	const auto source = *duel.handles().handle_of(hand.back());
	auto& magic = snapshot.state.cards.at(spell);
	magic.code = hole;
	const auto place_stone = [&](const flow::Handle handle, const domain::FieldColumn column)
	{
		auto& record = snapshot.state.cards.at(handle);
		record.code = stone;
		record.placement = domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK};
	};
	place_stone(source, domain::FieldColumn::C1);
	auto& deck = snapshot.state.player_boards[0].deck_zones;
	snapshot.state.cards.at(deck.front()).code = alternative;
	std::vector<domain::Player> expected{first};
	std::vector<domain::Player> offers{first};
	std::vector<std::size_t> counts{1};
	SUBCASE("黑洞同时送墓两张,由玩家先选后一张")
	{
		place_stone(*duel.handles().handle_of(hand[1]), domain::FieldColumn::C2);
		expected = {first, first};
		offers = expected;
		counts = {2, 1};
	}
	SUBCASE("回合玩家先放过,对方连续处理两张,回合玩家仍可发动")
	{
		const auto other = hand_of(duel, second);
		place_stone(*duel.handles().handle_of(other.front()), domain::FieldColumn::C1);
		place_stone(*duel.handles().handle_of(other.back()), domain::FieldColumn::C2);
		selector.pass_first = true;
		expected = {second, second, first};
		offers = {first, second, second, first};
		counts = {1, 2, 1, 1};
	}
	SUBCASE("双方放过,下个回合不能再用上回合送墓的白石")
	{
		selector.pass_first = true;
		expected.clear();
	}
	SUBCASE("只有亚白龙时不询问")
	{
		for (const auto handle: deck)
		{
			snapshot.state.cards.at(handle).code = alternative;
		}
		expected.clear();
		offers.clear();
		counts.clear();
	}
	SUBCASE("两张白石只有一个合法候选,第一条连锁处理后不再询问")
	{
		place_stone(*duel.handles().handle_of(hand[1]), domain::FieldColumn::C2);
		for (const auto handle: deck | std::views::drop(1))
		{
			snapshot.state.cards.at(handle).code = alternative;
		}
		snapshot.state.cards.at(deck.front()).code = dragon;
		counts = {2};
	}
	SUBCASE("雷破在结束阶段将白石送墓,处理后再起链")
	{
		magic.code = thunder;
		magic.placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	if (magic.code == hole)
	{
		REQUIRE(duel.activate(*duel.handles().resolve(spell), {.code = hole, .index = 0}).has_value());
		CHECK_FALSE(duel.can_activate(*duel.handles().resolve(source), {.code = stone, .index = 0}).has_value());
	}
	CHECK(selector.offered.empty());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.offered == offers);
	CHECK(selector.counts == counts);
	CHECK(selector.summoned == expected);
	CHECK(state::zone_of(*duel.handles().resolve(source)) == domain::Zone::GRAVEYARD);
	const auto settled = duel.snapshot();
	const auto hash = duel.hash();
	REQUIRE(duel.restore(settled).has_value());
	CHECK(duel.hash() == hash);
	REQUIRE(duel.advance_phase().has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.offered == offers);
	CHECK(selector.summoned == expected);
}

TEST_CASE("flow::Duel D2 太古的白石只需留墓至发动时,再次送墓可以再发动")
{
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode dragon{89631139};
	constexpr domain::CardCode torrential{53582587};
	// 仅模拟呼声在连锁中以攻击表示苏生白石,不涉及永续陷阱和怪兽之间的关联
	constexpr domain::CardCode revive{70500062};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{stone, dragon, torrential, revive});
	REQUIRE(cards.has_value());

	class ReviveSelector final : public TestSelector
	{
	public:
		bool revive_first{};
		std::vector<domain::CardCode> activated{};

		[[nodiscard]] auto choose_chain(const execution::ChainResponseDecision& decision) noexcept -> std::optional<std::size_t> override
		{
			const auto choices = decision.candidates;
			if (choices.empty())
			{
				return std::nullopt;
			}
			if (activated.empty())
			{
				CHECK(choices.size() == 2);
			}
			const auto first = revive_first ? domain::CardCode{70500062} : domain::CardCode{71039903};
			const auto index = choices.size() == 2 && choices.front().effect.code != first ? 1u : 0u;
			const auto code = choices[index].effect.code;
			CHECK(decision.length == (code == domain::CardCode{70500062} && !revive_first ? 1 : 0));
			activated.push_back(code);
			return index;
		}
	};
	ReviveSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 7;
	config.decks[0] = make_deck(12, dragon);
	config.decks[1] = make_deck(12, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const auto record = [&](const std::size_t index) -> flow::Snapshot::CardState&
	{
		return snapshot.state.cards.at(*duel.handles().handle_of(hand[index]));
	};
	record(0).code = stone;
	record(0).placement = domain::GraveyardPlacement{};
	record(0).move_provenance.turn_id = snapshot.turn_id;
	record(1).code = revive;
	record(1).placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_DOWN_DEFENSE};
	std::vector<domain::CardCode> expected{stone, revive};
	std::size_t occupied = 0;
	std::size_t summons = 1;
	SUBCASE("先苏生白石,失去发动机会")
	{
		selector.revive_first = true;
		expected = {revive};
		summons = 0;
	}
	SUBCASE("连锁苏生白石,仍能从卡组特殊召唤") {}
	SUBCASE("连锁苏生占满主怪兽区,不再选卡")
	{
		occupied = 4;
		summons = 0;
	}
	SUBCASE("发动前已经没有空位")
	{
		occupied = 5;
		expected.clear();
		summons = 0;
	}
	SUBCASE("激流葬将苏生的白石再送墓,重新开链")
	{
		record(2).code = torrential;
		record(2).placement = domain::SpellTrapPlacement{.column = domain::FieldColumn::C2, .position = domain::Position::FACE_DOWN_DEFENSE};
		expected = {stone, revive, torrential, stone};
		summons = 2;
	}
	for (std::size_t index = 0; index < occupied; ++index)
	{
		record(index + 2).placement = domain::MonsterPlacement{.column = domain::field_columns[index], .position = domain::Position::FACE_UP_ATTACK};
	}
	REQUIRE(duel.restore(snapshot).has_value());
	advance_to(duel, domain::Phase::END);
	CHECK(selector.activated == expected);
	CHECK(selector.calls == (expected.empty() ? 0 : 1) + summons);
	CHECK(zone_count(duel, config.first, domain::Zone::DECK) == 5 - summons);
}

TEST_CASE("flow::Duel D1 墓地起动只列出明确声明的效果,由所选实例支付代价")
{
	constexpr domain::CardCode priest{45644898};
	constexpr domain::CardCode stone{71039903};
	constexpr domain::CardCode spirit{45467446};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode dragon{89631139};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{priest, stone, spirit, fusion, dragon, ignition_monster, plain_spell});
	REQUIRE(cards.has_value());
	TestSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = 6;
	config.decks[0] = make_deck(8, dragon);
	config.decks[1] = make_deck(8, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);

	auto code = priest;
	auto candidate = spirit;
	SUBCASE("祭司送墓对象后苏生另一张白色灵龙") {}
	SUBCASE("白石除外自身回收青眼白龙")
	{
		code = stone;
		candidate = dragon;
	}
	SUBCASE("白石可以选择未正规召唤的究极龙,送回额外卡组")
	{
		code = stone;
		candidate = fusion;
	}

	auto snapshot = duel.snapshot();
	const auto hand = hand_of(duel, config.first);
	const std::array setup{code, code, candidate, ignition_monster, plain_spell, spirit};
	std::array<flow::Handle, setup.size()> handles{};
	for (std::size_t index = 0; index < setup.size(); ++index)
	{
		handles[index] = *duel.handles().handle_of(hand[index]);
		auto& record = snapshot.state.cards.at(handles[index]);
		record.code = setup[index];
		record.placement = domain::GraveyardPlacement{.index = static_cast<domain::GraveyardPlacement::size_type>(index)};
	}
	snapshot.state.cards.at(handles.back()).placement = domain::MonsterPlacement{.column = domain::FieldColumn::C1, .position = domain::Position::FACE_UP_ATTACK};
	REQUIRE(duel.restore(snapshot).has_value());
	const auto other = duel.handles().resolve(handles[0]).value();
	const auto source = duel.handles().resolve(handles[1]).value();
	const auto blue_eyes = duel.handles().resolve(handles[2]).value();
	const auto target = duel.handles().resolve(handles.back()).value();
	CHECK_FALSE(duel.can_activate(*duel.handles().resolve(handles[3]), {.code = ignition_monster, .index = 0}).has_value());
	CHECK_FALSE(duel.can_activate(*duel.handles().resolve(handles[4]), {.code = plain_spell, .index = 0}).has_value());
	const dsl::EffectRef effect{.code = code, .index = 1};
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	CHECK(entries.size() == 2);
	for (const auto handle: {handles[0], handles[1]})
	{
		const flow::ActivateAction expected{.card = handle, .effect = effect};
		CHECK(std::ranges::any_of(
			entries,
			[&](const flow::CatalogEntry& entry) noexcept -> bool
			{
			return entry.available && std::get<flow::ActivateAction>(entry.action) == expected;
			}
		));
	}
	REQUIRE(duel.can_activate(source, effect).has_value());
	CHECK(selector.calls == 0);
	REQUIRE(duel.activate(source, effect).has_value());
	CHECK(state::zone_of(other) == domain::Zone::GRAVEYARD);
	CHECK(source.get().move_provenance().reason.contains(domain::Reason::COST));
	if (code == priest)
	{
		CHECK(selector.calls == 2);
		CHECK(state::zone_of(source) == domain::Zone::DECK);
		CHECK(state::zone_of(target) == domain::Zone::GRAVEYARD);
		CHECK(state::zone_of(blue_eyes) == domain::Zone::MONSTER);
	}
	else
	{
		CHECK(selector.calls == 1);
		CHECK(state::zone_of(source) == domain::Zone::BANISHED);
		CHECK(state::zone_of(blue_eyes) == (candidate == fusion ? domain::Zone::EXTRA_DECK : domain::Zone::HAND));
	}
	const auto second = duel.can_activate(other, effect);
	REQUIRE_FALSE(second.has_value());
	CHECK(second.error().reason == domain::RejectReason::ALREADY_PERFORMED);
}

TEST_CASE("flow::Duel D2 死者苏生只能选择满足苏生限制的墓地怪兽")
{
	constexpr domain::CardCode reborn{83764718};
	constexpr domain::CardCode fusion{23995346};
	constexpr domain::CardCode dragon{89631139};
	constexpr dsl::EffectRef effect{.code = reborn, .index = 0};
	const TestEnvironment environment{std::array{std::filesystem::path{CG_CARDS_NEW_DIR}}};
	const auto cards = environment.library.build(std::array{reborn, fusion, dragon});
	REQUIRE(cards.has_value());

	class RebornSelector final : public TestSelector
	{
	public:
		[[nodiscard]] auto select_cards(const execution::CardSelectionDecision& decision) noexcept -> execution::Group override
		{
			CHECK(decision.player == domain::Player::FIRST);
			CHECK(decision.candidates.size() == 1);
			CHECK(decision.min == 1);
			CHECK(decision.max == 1);
			return TestSelector::select_cards(decision);
		}
	};

	RebornSelector selector{};
	flow::DuelConfig config{};
	config.hand_size = domain::total_field_columns + 2;
	config.decks[0] = make_deck(config.hand_size + 1, dragon);
	config.decks[1] = make_deck(config.hand_size + 1, dragon);
	flow::Duel duel{*cards, execution::DecisionDriver{selector.wait}, config};
	REQUIRE(duel.initialize().has_value());
	advance_to(duel, domain::Phase::MAIN_1);
	const auto hand = hand_of(duel, config.first);
	const auto spell = *duel.handles().handle_of(hand.front());
	const auto improper = *duel.handles().handle_of(hand.back());
	const auto target = *duel.handles().handle_of(hand_of(duel, domain::Player::SECOND).back());
	auto snapshot = duel.snapshot();
	snapshot.state.cards.at(spell).code = reborn;
	snapshot.state.cards.at(improper).code = fusion;
	snapshot.state.cards.at(improper).placement = domain::GraveyardPlacement{};
	std::optional<domain::RejectReason> rejection{};
	SUBCASE("双方墓地均为空,发动不可用")
	{
		snapshot.state.cards.at(improper).placement = domain::ExtraDeckPlacement{};
		rejection = domain::RejectReason::INVALID_TARGET;
	}
	SUBCASE("仅有直接送墓的究极龙,发动不可用")
	{
		rejection = domain::RejectReason::INVALID_TARGET;
	}
	SUBCASE("墓地有合法对象,发动方的主怪兽区已满")
	{
		for (const auto [index, column]: domain::field_columns | std::views::enumerate)
		{
			auto& record = snapshot.state.cards.at(*duel.handles().handle_of(hand[index + 1]));
			record.placement = domain::MonsterPlacement{.column = column, .position = domain::Position::FACE_UP_ATTACK};
		}
		rejection = domain::RejectReason::CANNOT_ACTIVATE;
	}
	SUBCASE("混有对方墓地的青眼白龙,只选它并召唤到自己场上") {}
	SUBCASE("对方另一张究极龙有正规召唤记录,可以苏生")
	{
		auto& record = snapshot.state.cards.at(target);
		record.code = fusion;
		record.permanent_flags.add_with(state::PermanentFlag::PROPERLY_SUMMONED);
	}
	const auto available = !rejection.has_value();
	if (rejection != domain::RejectReason::INVALID_TARGET)
	{
		snapshot.state.cards.at(target).placement = domain::GraveyardPlacement{};
	}

	REQUIRE(duel.restore(snapshot).has_value());
	const auto source = duel.handles().resolve(spell).value();
	const auto before = duel.hash();
	const auto entries = duel.expand(flow::CatalogAction::ACTIVATE);
	REQUIRE(entries.size() == 1);
	CHECK(entries.front().available == available);
	const auto check = duel.can_activate(source, effect);
	REQUIRE(check.has_value() == available);
	CHECK(selector.calls == 0);
	CHECK(duel.hash() == before);
	const auto activated = duel.activate(source, effect);
	REQUIRE(activated.has_value() == available);
	if (!available)
	{
		CHECK(entries.front().reason == rejection);
		CHECK(check.error().reason == entries.front().reason);
		CHECK(activated.error().reason == entries.front().reason);
		CHECK(selector.calls == 0);
		CHECK(duel.hash() == before);
		return;
	}
	CHECK(selector.calls == 1);
	CHECK(state::zone_of(*duel.handles().resolve(improper)) == domain::Zone::GRAVEYARD);
	const auto field = field_of(duel, config.first);
	REQUIRE(field.size() == 1);
	CHECK(duel.handles().handle_of(field.front()) == target);
}
