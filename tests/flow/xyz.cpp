#include <algorithm>
#include <array>

#include <cg/execution/effect_executor.hpp>
#include <cg/flow/match_record.hpp>
#include <cg/service/match_driver.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include "../support.hpp"
#include "session_checks.hpp"

namespace
{
	using namespace cg;
	using test::checked_status;
	using Status = flow::SessionStatus;
	using Column = domain::FieldColumn;
	using Position = domain::Position;
	using Zone = domain::Zone;
	using Action = flow::SpecialSummonAction;
	constexpr auto first = domain::Player::FIRST;
	constexpr auto second = domain::Player::SECOND;
	constexpr domain::CardCode infinity{10443957}, nova{58069384}, cyber{70095154}, ufo{7602840}, antares{42391240}, judgment{41420027}, blue{89631139};

	[[nodiscard]] auto configuration() -> flow::DuelConfig
	{
		flow::DuelConfig config{};
		config.hand_size = 6;
		config.decks[0].assign(10, ufo);
		config.decks[1].assign(10, blue);
		config.extra_decks[0] = {nova, infinity, infinity};
		return config;
	}

	[[nodiscard]] auto prepare(flow::Snapshot& setup, const domain::Player player = first, const std::size_t monsters = 5) -> flow::handles_type
	{
		setup.phase = domain::Phase::MAIN_1;
		auto own = setup.state.player_boards[std::to_underlying(player)].selection_order;
		std::ranges::stable_partition(
			own,
			[&](const auto handle)
			{
				return domain::zone_of(setup.state.cards.at(handle).placement) == Zone::HAND;
			}
		);
		for (std::size_t index = 0; index < monsters; ++index)
		{
			setup.state.cards.at(own[index]).placement = domain::MonsterPlacement{domain::field_columns[index], Position::FACE_UP_ATTACK};
		}
		return own;
	}

	[[nodiscard]] auto summon(const flow::Handle target, const domain::CardCode code, const std::size_t route, flow::handles_type materials, const Column column) -> Action
	{
		return {target, dsl::SummonProcedureRef{code, route}, Action::xyz_materials_type{std::move(materials)},
		        domain::RelativePlayer::SELF, domain::MonsterPlacement{column, Position::FACE_UP_ATTACK}};
	}
}

TEST_CASE("flow::Xyz 超量承接、召唤无效、归属和快照")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	constexpr domain::CardCode negate_only{70500080}, mandatory{70500078};
	const auto cards = environment.library.build(std::array{infinity, nova, cyber, ufo, blue, judgment, negate_only, mandatory}).value();
	const auto config = configuration();
	flow::MatchRecord record;
	flow::DuelSession session{78, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	const auto own = prepare(setup);
	auto& instances = setup.state.cards;
	const auto other = setup.state.player_boards[1].selection_order;
	instances.at(own[0]).code = cyber;
	instances.at(own[1]).code = cyber;
	instances.at(own[1]).owner = second;
	instances.at(own[2]).code = nova;
	const auto start = summon(own[6], nova, 0, {own[1], own[0]}, Column::C1);
	const auto overlay = summon(own[8], infinity, 1, {own[6]}, Column::C1);
	REQUIRE(session.restore(setup));
	const auto before = session.hash();
	const auto steps = record.steps.size();
	for (const auto& invalid: {
			     summon(own[6], nova, 0, {own[0], own[0]}, Column::C1),
			     summon(own[6], nova, 0, {own[0], own[2]}, Column::C1),
			     summon(own[6], nova, 1, {own[0], own[1]}, Column::C1),
			     summon(own[6], nova, 0, {own[0], own[1]}, Column::C4),
			     summon(own[7], infinity, 0, {own[2]}, Column::C3),
			     summon(own[7], infinity, 1, {own[0]}, Column::C1),
			     summon(own[7], infinity, 1, {own[2], own[2]}, Column::C3)})
	{
		CHECK_FALSE(session.start(invalid));
	}
	CHECK(session.hash() == before);
	CHECK(record.steps.size() == steps);

	REQUIRE(checked_status(session.start(start)) == Status::IDLE);
	const auto& saved = std::get<Action>(std::get<flow::DuelAction>(record.steps.back().input));
	CHECK(std::get<Action::xyz_materials_type>(saved.parameters).cards == flow::handles_type{own[0], own[1]});
	auto after = session.snapshot().value();
	CHECK(after.state.cards.at(own[6]).overlays == flow::handles_type{own[0], own[1]});
	for (const auto handle: {own[0], own[1]})
	{
		CHECK(domain::zone_of(after.state.cards.at(handle).placement) == Zone::OVERLAY);
		CHECK(after.state.cards.at(handle).generation > instances.at(handle).generation);
		CHECK_FALSE(std::ranges::contains(after.state.player_boards[0].selection_order, handle));
	}

	SUBCASE("拒绝孤儿、多宿主、自环、嵌套、重复和牌堆冲突,不破坏当前局面")
	{
		const auto hash = session.hash();
		for (int test = 0; test < 9; ++test)
		{
			CAPTURE(test);
			auto bad = after;
			auto& state = bad.state;
			auto& list = state.cards.at(own[6]).overlays;
			switch (test)
			{
				case 0:
					list.clear();
					break;
				case 1:
					state.cards.at(own[2]).overlays = {own[0]};
					break;
				case 2:
					list.push_back(own[6]);
					break;
				case 3:
					state.cards.at(own[0]).overlays = {own[1]};
					break;
				case 4:
					list.push_back(own[0]);
					break;
				case 5:
					state.player_boards[0].deck_zones.push_back(own[1]);
					break;
				case 6:
					state.player_boards[1].selection_order.push_back(own[1]);
					break;
				case 7:
					list.push_back(own[3]);
					break;
				case 8:
					state.cards.at(own[6]).placement = domain::GraveyardPlacement{};
					break;
			}
			CHECK_FALSE(session.restore(bad));
			CHECK(session.hash() == hash);
		}
	}
	SUBCASE("仅无效时宿主和全部素材规则送墓,素材必发一次")
	{
		auto& trap = after.state.cards.at(other[0]);
		trap.code = negate_only;
		trap.placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		after.state.cards.at(own[1]).code = mandatory;
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(overlay)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.limited_special_summons[0].empty());
		CHECK(result.state.player_boards[1].life_points == config.life_points + 100);
		for (const auto handle: {own[8], own[0], own[1], own[6]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::DESTROY));
		}
	}
	SUBCASE("上级召唤解放新星,附属卡按规则送墓并发动必发效果")
	{
		after.state.cards.at(own[0]).code = mandatory;
		REQUIRE(session.restore(after));
		const flow::NormalSummonAction tribute{own[5], Column::C1, {own[6]}, domain::NormalSummonType::SUMMON};
		REQUIRE(checked_status(session.start(tribute)) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.player_boards[0].life_points == config.life_points + 100);
		CHECK(result.state.cards.at(own[6]).move_provenance.reason.contains(domain::Reason::RELEASE));
		for (const auto handle: {own[0], own[1]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::RELEASE));
		}
	}
	SUBCASE("神宣破坏无限,素材只按规则清算一次,可再叠放")
	{
		auto& trap = after.state.cards.at(other[0]);
		trap.code = judgment;
		trap.placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(overlay)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.limited_special_summons[0].empty());
		CHECK(result.state.cards.at(own[8]).overlays.empty());
		CHECK(result.state.cards.at(own[8]).move_provenance.reason.contains(domain::Reason::DESTROY));
		for (const auto handle: {own[0], own[1], own[6]})
		{
			const auto& card = result.state.cards.at(handle);
			CHECK(domain::zone_of(card.placement) == Zone::GRAVEYARD);
			CHECK(card.controller == card.owner);
			CHECK(card.move_provenance.reason.contains(domain::Reason::RULE));
			CHECK_FALSE(card.move_provenance.reason.contains(domain::Reason::DESTROY));
			CHECK(std::ranges::count(result.state.player_boards[std::to_underlying(card.owner)].selection_order, handle) == 1);
		}
		REQUIRE(checked_status(session.start(summon(own[7], infinity, 1, {own[2]}, Column::C3))) == Status::IDLE);
	}
	SUBCASE("直接素材只有新星,承接两张同名电子龙,限次与检查点按实例核对")
	{
		REQUIRE(checked_status(session.start(overlay)) == Status::IDLE);
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
		const auto& result = checkpoint.snapshot.state.cards;
		const auto& host = result.at(own[8]);
		CHECK(host.summon_record.method == domain::SummonMethod::XYZ);
		CHECK(host.summon_record.materials == flow::handles_type{own[6]});
		CHECK(host.overlays == flow::handles_type{own[0], own[1], own[6]});
		CHECK(result.at(own[6]).overlays.empty());
		CHECK(result.at(own[6]).summon_record.materials == flow::handles_type{own[0], own[1]});
		REQUIRE(session.restore(checkpoint.snapshot));
		CHECK_FALSE(session.start(summon(own[7], infinity, 1, {own[2]}, Column::C3)));
		REQUIRE(flow::MatchReplay::run(79, cards, record, &checkpoint));
		auto tampered = checkpoint;
		auto& list = tampered.snapshot.state.cards.at(own[8]).overlays;
		std::swap(list[0], list[1]);
		CHECK_FALSE(flow::MatchReplay::run(80, cards, record, &tampered));
	}
	SUBCASE("战斗破坏清算")
	{
		after.phase = domain::Phase::BATTLE;
		after.turn_player = second;
		after.state.cards.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(after));
		REQUIRE(checked_status(session.start(flow::DeclareAttackAction{other[0], own[6]})) == Status::IDLE);
		const auto result = session.snapshot().value();
		for (const auto handle: {own[0], own[1], own[6]})
		{
			CHECK(domain::zone_of(result.state.cards.at(handle).placement) == Zone::GRAVEYARD);
		}
	}
	REQUIRE(flow::MatchReplay::run(81, cards, record).value()->hash() == session.hash());
}

TEST_CASE("client::Xyz 两套满场各46解,同名实例的路线、撤回、落点与权威端一致")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, antares, blue}).value();
	const auto config = configuration();
	service::MatchDriver driver{50, cards, config};
	REQUIRE(driver.initialize());
	auto setup = driver.snapshot().value();
	const auto own = prepare(setup);
	setup.state.cards.at(own[0]).code = nova;
	for (const auto last: {ufo, antares})
	{
		setup.state.cards.at(own[4]).code = last;
		auto solutions = 0;
		for (const auto [columns, mask]: std::array<std::pair<unsigned, unsigned>, 5>{{{1, 0x61}, {14, 0x6e}, {22, 0x76}, {26, 0x7a}, {28, 0x7c}}})
		{
			const auto update = driver.restore(setup).value();
			client::Session actor{50, first};
			REQUIRE(actor.apply(update.first));
			REQUIRE(actor.special_summon_candidates().size() == 2);
			REQUIRE(actor.begin_special_summon({first, Zone::EXTRA_DECK, {}, 2}));
			REQUIRE(actor.special_summon_draft()->routes.size() == 2);
			REQUIRE_FALSE(actor.special_summon_draft()->route);
			REQUIRE(actor.select_route(1));
			REQUIRE(actor.toggle_input({first, Zone::MONSTER, Column::C1, {}}));
			REQUIRE(actor.select_destination(domain::MonsterLocation{Column::C1}));
			REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
			if (columns != 1)
			{
				REQUIRE(actor.select_route(0));
				CHECK(actor.special_summon_draft()->selected.empty());
				CHECK_FALSE(actor.confirm());
				for (std::size_t index = 1; index < 5; ++index)
				{
					if (columns & (1u << index))
					{
						REQUIRE(actor.toggle_input({first, Zone::MONSTER, domain::field_columns[index], {}}));
					}
				}
				const auto last_selected = actor.special_summon_draft()->selected.back();
				REQUIRE(actor.undo());
				REQUIRE(actor.special_summon_draft()->candidates.size() == 2);
				REQUIRE(actor.toggle_input(last_selected));
				REQUIRE(actor.select_destination(actor.special_summon_draft()->destinations.front()));
				REQUIRE(actor.select_position(Position::FACE_UP_ATTACK));
			}
			const auto destinations = actor.special_summon_draft()->destinations;
			const auto request = actor.confirm().value();
			auto action = std::get<flow::action::SpecialSummon>(request.action);
			if (columns == 1)
			{
				auto occupied = action;
				occupied.placement = domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK};
				const auto invalid = driver.start(first, request.id, occupied);
				REQUIRE_FALSE(invalid);
				const auto rejection = std::unexpected{service::PlayerError{invalid.error().reason}};
				REQUIRE(actor.resolve(request.request, rejection));
				CHECK(actor.special_summon_draft()->selected.size() == 1);
				REQUIRE(actor.select_destination(domain::ExtraMonsterLocation{Column::EX2}));
				REQUIRE(actor.select_position(Position::FACE_UP_DEFENSE));
				const auto retry = actor.confirm().value();
				CHECK_FALSE(actor.resolve(request.request, rejection));
				REQUIRE(driver.start(first, retry.id, retry.action));
				CHECK_FALSE(driver.start(first, request.id, request.action));
				REQUIRE(actor.resolve(retry.request, {}));
			}
			for (const auto position: {Position::FACE_UP_ATTACK, Position::FACE_UP_DEFENSE})
			{
				for (auto index = 0uz; index < 7; ++index)
				{
					CAPTURE(columns);
					CAPTURE(index);
					if (index < 5)
					{
						action.placement = domain::MonsterPlacement{domain::field_columns[index], position};
					}
					else
					{
						action.placement = domain::ExtraMonsterPlacement{domain::extra_columns[index - 5], position};
					}
					const auto allowed = (mask & (1u << index)) != 0;
					CHECK(std::ranges::contains(destinations, domain::direct_location_of(action.placement)) == allowed);
					const auto reset = driver.restore(setup).value();
					const auto result = driver.start(first, reset.first.actions->id, action);
					REQUIRE(result.has_value() == allowed);
					if (result)
					{
						++solutions;
						const auto state = driver.snapshot().value();
						CHECK(state.state.cards.at(own[8]).overlays.size() == (columns == 1 ? 1 : 3));
						CHECK(domain::zone_of(state.state.cards.at(own[7]).placement) == Zone::EXTRA_DECK);
					}
				}
			}
		}
		CHECK(solutions == 46);
	}
}

TEST_CASE("flow::Xyz 无限直接响应强欲之壶,取除时按实例支付并校验待答重放")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	constexpr domain::CardCode pot{55144522};
	const auto cards = environment.library.build(std::array{infinity, nova, cyber, ufo, blue, pot}).value();
	const auto check = [&](const domain::Player controller, const domain::Player actor, const auto slot, const auto count, const auto choice)
	{
		CAPTURE(controller);
		CAPTURE(actor);
		CAPTURE(slot);
		CAPTURE(count);
		CAPTURE(choice);
		const bool shared = slot >= domain::field_columns.size();
		const auto column = shared ? domain::extra_columns[slot - domain::field_columns.size()] : domain::field_columns[slot];
		const auto rival = controller == first ? second : first;
		auto config = configuration();
		config.first = controller;
		if (controller == second)
		{
			std::swap(config.decks[0], config.decks[1]);
			std::swap(config.extra_decks[0], config.extra_decks[1]);
		}

		flow::MatchRecord record;
		flow::DuelSession session{91, cards, config, record};
		REQUIRE(checked_status(session.initialize()) == Status::IDLE);
		auto setup = session.snapshot().value();
		const auto own = prepare(setup, controller, count == 3 ? 2 : 1);
		auto& instances = setup.state.cards;
		if (count == 3)
		{
			instances.at(own[0]).code = cyber;
			instances.at(own[1]).code = cyber;
			instances.at(own[1]).owner = rival;
		}
		else
		{
			instances.at(own[0]).code = count ? nova : infinity;
		}
		const auto host = own[count ? 8 : 0];
		if (!count)
		{
			if (shared)
			{
				instances.at(host).placement = domain::ExtraMonsterPlacement{column, Position::FACE_UP_ATTACK};
			}
			else
			{
				instances.at(host).placement = domain::MonsterPlacement{column, Position::FACE_UP_ATTACK};
			}
		}
		REQUIRE(session.restore(setup));
		if (count == 3)
		{
			REQUIRE(checked_status(session.start(summon(own[6], nova, 0, {own[0], own[1]}, Column::C1))) == Status::IDLE);
		}
		if (count)
		{
			auto overlay = summon(host, infinity, 1, {own[count == 1 ? 0 : 6]}, column);
			if (shared)
			{
				overlay.placement = domain::ExtraMonsterPlacement{column, Position::FACE_UP_ATTACK};
			}
			REQUIRE(checked_status(session.start(overlay)) == Status::IDLE);
		}

		auto position = session.snapshot().value();
		auto& board = position.state.cards;
		position.turn_player = actor;
		flow::handles_type spells;
		for (const auto handle: position.state.player_boards[std::to_underlying(actor)].selection_order)
		{
			if (domain::zone_of(board.at(handle).placement) == Zone::HAND && spells.size() < 2)
			{
				spells.push_back(handle);
				board.at(handle).code = pot;
			}
		}
		REQUIRE(spells.size() == 2);
		REQUIRE(session.restore(position));
		const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, position};
		flow::PlayerSession player{session, controller};
		flow::PlayerSession opponent{session, rival};
		const auto activate = [&](const flow::Handle spell)
		{
			REQUIRE(checked_status(session.start(flow::ActivateAction{spell, {pot, 0}})) == Status::WAITING);
			return checked_status(test::place_hand_spell(session));
		};
		const auto deck_size = [&](const flow::Snapshot& snapshot)
		{
			return snapshot.state.player_boards[std::to_underlying(actor)].deck_zones.size();
		};
		const auto spell = spells[0];
		const auto status = activate(spell);
		if (count == 0 || choice == count)
		{
			const auto pass = [&](const Status current)
			{
				if (count == 0)
				{
					REQUIRE(current == Status::IDLE);
					return;
				}
				REQUIRE(current == Status::WAITING);
				REQUIRE(checked_status(player.reply(session.pending()->id, {})) == Status::IDLE);
			};
			pass(status);
			pass(activate(spells[1]));
			const auto result = session.snapshot().value();
			CHECK(result.state.cards.at(host).overlays.size() == count);
			CHECK(deck_size(result) + 4 == deck_size(position));
			return;
		}
		REQUIRE(status == Status::WAITING);
		const auto chain = session.pending().value();
		REQUIRE(chain.player == controller);
		const auto& responses = std::get<flow::DecisionRequest::ChainResponseDecision>(chain.payload).candidates;
		REQUIRE(responses.size() == 1);
		CHECK(responses.front().effect == dsl::EffectRef{infinity, 2});
		REQUIRE(checked_status(player.reply(chain.id, {0})) == Status::WAITING);
		const auto request = session.pending().value();
		auto materials = count == 1 ? flow::handles_type{own[0]} : flow::handles_type{own[0], own[1], own[6]};
		const auto& request_selection = std::get<flow::DecisionRequest::OverlaySelectionDecision>(request.payload);
		CHECK(request_selection.host == host);
		CHECK(request_selection.candidates == materials);
		const auto prompt = player.pending().value().value();
		const auto& selection = std::get<flow::PlayerDecisionView::OverlaySelectionDecision>(prompt.payload);
		CHECK(selection.host.column == column);
		CHECK(selection.host.zone == (shared ? Zone::EXTRA_MONSTER : Zone::MONSTER));
		CHECK(selection.valid_for(player.view().value()));
		CHECK_FALSE(opponent.pending().value());
		const auto before = session.hash();
		const auto steps = record.steps.size();
		CHECK_FALSE(opponent.reply(prompt.id, {0}));
		CHECK_FALSE(player.reply(chain.id, {0}));
		CHECK_FALSE(player.reply(prompt.id, {}));
		CHECK_FALSE(player.reply(prompt.id, {0, 1}));
		CHECK_FALSE(player.reply(prompt.id, {materials.size()}));
		CHECK(session.pending()->id == prompt.id);
		CHECK(session.hash() == before);
		CHECK(record.steps.size() == steps);
		const auto replay = flow::MatchReplay::run(92, cards, record, &checkpoint);
		REQUIRE(replay);
		CHECK((*replay)->hash() == before);
		REQUIRE(checked_status(player.reply(prompt.id, {choice})) == Status::IDLE);
		CHECK_FALSE(player.reply(prompt.id, {choice}));
		const auto result = session.snapshot().value();
		const auto& removed = result.state.cards.at(materials[choice]);
		CHECK(domain::zone_of(removed.placement) == Zone::GRAVEYARD);
		CHECK(removed.controller == (choice == 1 ? rival : controller));
		CHECK(removed.move_provenance.reason.contains(domain::Reason::COST));
		CHECK(domain::zone_of(removed.move_provenance.placement) == Zone::OVERLAY);
		materials.erase(materials.begin() + static_cast<std::ptrdiff_t>(choice));
		CHECK(result.state.cards.at(host).overlays == materials);
		CHECK(result.state.cards.at(host).summon_record.materials == flow::handles_type{own[count == 1 ? 0 : 6]});
		CHECK(result.state.cards.at(spell).move_provenance.reason.contains(domain::Reason::DESTROY));
		CHECK(deck_size(result) == deck_size(position));
		REQUIRE(activate(spells[1]) == Status::IDLE);
		CHECK(deck_size(session.snapshot().value()) + 2 == deck_size(position));
		REQUIRE(flow::MatchReplay::run(93, cards, record, &checkpoint));
	};

	// 每席、每格、双方各发动两次。无素材、单素材、三种取除序号与连续放弃。
	for (const auto controller: {first, second})
	{
		for (const auto actor: {first, second})
		{
			for (auto slot = 0uz; slot < domain::field_columns.size() + domain::extra_columns.size(); ++slot)
			{
				check(controller, actor, slot, 0uz, 0uz);
				check(controller, actor, slot, 1uz, 0uz);
				for (auto choice = 0uz; choice <= 3; ++choice)
				{
					check(controller, actor, slot, 3uz, choice);
				}
			}
		}
	}
}

TEST_CASE("flow::Xyz 单素材支付、发动资格和无效后的事件")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	constexpr domain::CardCode ignition{70500002}, counter{70500012}, protected_field{70500052}, shield{70500054};
	constexpr domain::CardCode battle_trigger{70500065}, mandatory{70500078};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue, ignition, counter, protected_field, shield, battle_trigger, mandatory}).value();
	const auto config = configuration();
	flow::DuelSession session{94, cards, config};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	const auto own = prepare(setup);
	const auto other = setup.state.player_boards[1].selection_order;
	setup.state.cards.at(own[0]).code = nova;
	setup.state.cards.at(own[1]).code = ignition;
	setup.state.cards.at(own[2]).code = ignition;
	REQUIRE(session.restore(setup));
	REQUIRE(checked_status(session.start(summon(own[8], infinity, 1, {own[0]}, Column::C1))) == Status::IDLE);
	auto position = session.snapshot().value();
	auto& board = position.state.cards;
	const flow::ActivateAction draw{own[1], {ignition, 0}};
	const auto respond = [&]
	{
		const auto response = session.pending().value();
		REQUIRE(response.player == first);
		const auto& options = std::get<flow::DecisionRequest::ChainResponseDecision>(response.payload).candidates;
		REQUIRE(options.size() == 1);
		CHECK(options.front().source == own[8]);
		REQUIRE(checked_status(session.reply(first, response.id, {0})) == Status::WAITING);
		const auto payment = session.pending().value();
		const auto& selection = std::get<flow::DecisionRequest::OverlaySelectionDecision>(payment.payload);
		CHECK(selection.host == own[8]);
		CHECK(selection.candidates == flow::handles_type{own[0]});
		return checked_status(session.reply(first, payment.id, {0}));
	};

	SUBCASE("无素材不能响应")
	{
		setup.state.cards.at(own[0]).code = infinity;
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(draw)) == Status::IDLE);
	}
	SUBCASE("印刷路线支付后同回合不能再发动,对方回合恢复")
	{
		const auto host = own[7];
		const auto opponent = other[0];
		auto& initial = setup.state.cards;
		initial.at(own[0]).code = ufo;
		initial.at(opponent).code = ignition;
		initial.at(opponent).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(summon(host, infinity, 0, {own[0], own[3], own[4]}, Column::C1))) == Status::IDLE);
		REQUIRE(checked_status(session.start(draw)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {0})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {1})) == Status::IDLE);
		CHECK(session.snapshot()->state.cards.at(host).overlays.size() == 2);
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[2], {ignition, 0}})) == Status::IDLE);
		for (const auto advance: {flow::AdvancePhaseAction{domain::Phase::END}, flow::AdvancePhaseAction{},
		                          flow::AdvancePhaseAction{domain::Phase::STANDBY}, flow::AdvancePhaseAction{domain::Phase::MAIN_1}})
		{
			REQUIRE(checked_status(session.start(advance)) == Status::IDLE);
		}
		REQUIRE(checked_status(session.start(flow::ActivateAction{opponent, {ignition, 0}})) == Status::WAITING);
		CHECK(session.pending()->player == first);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {})) == Status::IDLE);
	}
	SUBCASE("不能无效发动时不提供响应,已在场的魔法效果仍可响应")
	{
		board.at(own[5]).code = protected_field;
		REQUIRE(session.restore(position));
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[5], {protected_field, 0}})) == Status::IDLE);
		CHECK(session.snapshot()->state.cards.at(own[8]).overlays.size() == 1);
		// 场地区域的持续保护只禁止无效发动,不会阻止该发动连锁建立。
		const auto before = session.snapshot()->state.player_boards[0].deck_zones;
		REQUIRE(checked_status(session.start(draw)) == Status::IDLE);
		CHECK(session.snapshot()->state.player_boards[0].deck_zones.size() + 1 == before.size());
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[5], {protected_field, 1}})) == Status::WAITING);
		REQUIRE(respond() == Status::IDLE);
		CHECK(session.snapshot()->state.player_boards[0].life_points == config.life_points + 100);
	}
	SUBCASE("来源为代价回到牌组,只无效该环")
	{
		board.at(own[5]).code = shield;
		board.at(own[5]).placement = domain::FieldSpellPlacement{Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(position));
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[5], {shield, 2}})) == Status::WAITING);
		REQUIRE(respond() == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(domain::zone_of(result.state.cards.at(own[5]).placement) == Zone::DECK);
		CHECK(result.state.player_boards[0].life_points == config.life_points);
	}
	SUBCASE("破坏抗性不阻止发动无效,素材送墓只触发一次")
	{
		board.at(own[0]).code = mandatory;
		board.at(own[5]).code = shield;
		board.at(own[5]).placement = domain::FieldSpellPlacement{Position::FACE_UP_ATTACK};
		REQUIRE(session.restore(position));
		REQUIRE(checked_status(session.start(draw)) == Status::WAITING);
		REQUIRE(respond() == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(domain::zone_of(result.state.cards.at(own[1]).placement) == Zone::MONSTER);
		CHECK(result.state.player_boards[0].life_points == config.life_points + 100);
		CHECK(result.state.player_boards[0].deck_zones == position.state.player_boards[0].deck_zones);
		CHECK(result.state.cards.at(own[8]).overlays.empty());
	}
	SUBCASE("放弃保留响应机会,反击陷阱无效无限不退还代价")
	{
		REQUIRE(checked_status(session.start(draw)) == Status::WAITING);
		REQUIRE(checked_status(session.reply(first, session.pending()->id, {})) == Status::IDLE);
		auto next = session.snapshot().value();
		auto& trap = next.state.cards.at(other[0]);
		trap.code = counter;
		trap.placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(next));
		REQUIRE(checked_status(session.start(flow::ActivateAction{own[2], {ignition, 0}})) == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {})) == Status::WAITING);
		REQUIRE(respond() == Status::WAITING);
		REQUIRE(checked_status(session.reply(second, session.pending()->id, {0})) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(domain::zone_of(result.state.cards.at(own[8]).placement) == Zone::GRAVEYARD);
		CHECK(result.state.cards.at(own[0]).move_provenance.reason.contains(domain::Reason::COST));
		CHECK_FALSE(result.state.cards.at(own[0]).move_provenance.reason.contains(domain::Reason::RULE));
	}
	SUBCASE("计算后仍在场的无限仅在未确定战破时能响应")
	{
		position.phase = domain::Phase::BATTLE;
		position.turn_player = second;
		board.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		board.at(own[3]).code = battle_trigger;
		bool destroyed = true;
		SUBCASE("青眼攻击无限") {}
		SUBCASE("青眼攻击其他怪兽")
		{
			destroyed = false;
		}
		REQUIRE(session.restore(position));
		auto status = checked_status(session.start(flow::DeclareAttackAction{other[0], destroyed ? own[8] : own[4]}));
		if (status == Status::WAITING && std::holds_alternative<flow::DecisionRequest::TriggerOrderDecision>(session.pending()->payload))
		{
			status = checked_status(session.reply(first, session.pending()->id, {0, 1}));
		}
		if (!destroyed)
		{
			REQUIRE(status == Status::WAITING);
			status = respond();
		}
		REQUIRE(status == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.cards.at(own[0]).move_provenance.reason.contains(destroyed ? domain::Reason::RULE : domain::Reason::COST));
		if (destroyed)
		{
			CHECK(result.state.player_boards[0].life_points == config.life_points - (3000 - 2300) + 200);
		}
	}
}

TEST_CASE("execution::Xyz 当前攻击力只计算自身仍持有的素材,叠放记录只含直接素材")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, cyber}).value();
	state::State world{};
	state::Modify modify{world};
	test::TestSelector selector{};
	std::mt19937_64 random{42};
	execution::EffectExecutor executor{world, random, selector.decisions, cards};
	const auto& resolver = executor.state_resolver();

	auto& host = world.create_card(first, infinity);
	auto& other = world.create_card(first, infinity);
	auto& base = world.create_card(first, nova);
	auto& a = world.create_card(first, cyber);
	auto& b = world.create_card(second, cyber);
	modify.place(host, first, domain::ExtraMonsterPlacement{Column::EX1, Position::FACE_UP_ATTACK});
	modify.place(other, first, domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK});
	modify.place(base, first, domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK});
	modify.place(a, first, domain::MonsterPlacement{Column::C3, Position::FACE_UP_ATTACK});
	modify.place(b, first, domain::MonsterPlacement{Column::C4, Position::FACE_UP_ATTACK});
	CHECK(resolver.effective_monster_attack(host) == 2100);
	REQUIRE(modify.attach_overlays(base, {a, b}));
	REQUIRE(modify.attach_overlays(host, {base}));
	modify.set_summon_record(host, {domain::CardSubtype::XYZ}, first, domain::SummonMethod::XYZ, domain::ExtraDeckPlacement{}, {base});
	CHECK(resolver.printed_monster_attack(host) == 2100);
	CHECK(resolver.origin_monster_attack(host) == 2100);
	CHECK(resolver.effective_monster_attack(host) == 2700);
	CHECK(resolver.effective_monster_attack(other) == 2100);
	modify.change_position(host, Position::FACE_DOWN_DEFENSE);
	CHECK(resolver.effective_monster_attack(host) == 2100);
	modify.change_position(host, Position::FACE_UP_ATTACK);
	CHECK(resolver.effective_monster_attack(host) == 2700);
	modify.add_lingering_modifier({.source = other, .target = host, .primitive = dsl::Primitive::NEGATE_EFFECTS, .lifetime = dsl::StateLifetime::UNTIL_END_OF_TURN, .args = {}});
	CHECK(resolver.effective_monster_attack(host) == 2100);
	CHECK_FALSE(modify.detach_overlay(other, b));
	CHECK_FALSE(modify.detach_overlay(host, other));
	REQUIRE(modify.detach_overlay(host, b));
	CHECK_FALSE(modify.detach_overlay(host, b));
	CHECK(b.controller() == second);
	CHECK(state::zone_of(b) == Zone::GRAVEYARD);
	modify.clear_lingerings(dsl::StateLifetime::UNTIL_END_OF_TURN);
	CHECK(resolver.effective_monster_attack(host) == 2500);
	CHECK(host.summon_record().materials.size() == 1);
	SUBCASE("宿主离场只清算剩余素材,已支付的同名卡不再移动")
	{
		const state::CardRelation paid{b};
		REQUIRE(modify.move_to_graveyard(host, {domain::Reason::EFFECT}));
		CHECK(host.overlays().empty());
		CHECK(paid.related());
		CHECK(b.move_provenance().reason.contains(domain::Reason::COST));
		CHECK(a.move_provenance().reason.contains(domain::Reason::RULE));
		CHECK(base.move_provenance().reason.contains(domain::Reason::RULE));
		return;
	}
	SUBCASE("连续取除直到没有素材") {}
	REQUIRE(modify.detach_overlay(host, a));
	CHECK(resolver.effective_monster_attack(host) == 2300);
	REQUIRE(modify.detach_overlay(host, base));
	CHECK(resolver.effective_monster_attack(host) == 2100);
	CHECK(host.summon_record().materials.size() == 1);
}

TEST_CASE("state::Xyz 附属素材不占位,翻面和转移控制权保留,离场清算归还持有者")
{
	state::State world{};
	state::Modify modify{world};
	const state::Query query{world};
	auto& host = world.create_card(first, nova);
	auto& a = world.create_card(first, cyber);
	auto& b = world.create_card(second, cyber);
	modify.place(host, first, domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK});
	modify.place(a, first, domain::MonsterPlacement{Column::C2, Position::FACE_UP_ATTACK});
	modify.place(b, first, domain::ExtraMonsterPlacement{Column::EX2, Position::FACE_UP_ATTACK});
	const state::CardRelation relation{a};
	CHECK_FALSE(modify.attach_overlays(host, {a, b, a}));
	CHECK_FALSE(modify.attach_overlays(host, {a, host}));
	CHECK(relation.related());
	CHECK(host.overlays().empty());
	REQUIRE(modify.attach_overlays(host, {a, b}));
	CHECK_FALSE(relation.related());
	CHECK(query.count_zone_card(first, Zone::MONSTER) == 1);
	CHECK(query.count_zone_card(first, Zone::EXTRA_MONSTER) == 0);
	CHECK(query.collect_zone_card(first, Zone::OVERLAY).empty());
	CHECK_FALSE(domain::is_bag_zone(a.placement()));
	CHECK_FALSE(domain::is_field_zone(a.placement()));
	CHECK_FALSE(domain::position_of(a.placement()));
	CHECK_FALSE(domain::column_of(a.placement()));
	CHECK_FALSE(modify.move_to_hand(a, {domain::Reason::EFFECT}));
	CHECK(state::zone_of(a) == Zone::OVERLAY);
	modify.change_position(host, Position::FACE_DOWN_DEFENSE);
	REQUIRE(host.overlays().size() == 2);
	REQUIRE(modify.move_to_monster(host, second, {domain::Reason::EFFECT}, {Column::C4, Position::FACE_UP_ATTACK}));
	REQUIRE(host.overlays().size() == 2);
	CHECK(host.controller() == second);
	SUBCASE("回额外")
	{
		REQUIRE(modify.move_to_extra_deck(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("回卡组")
	{
		REQUIRE(modify.move_to_deck_top(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("除外")
	{
		REQUIRE(modify.move_to_banished(host, {domain::Reason::EFFECT}));
	}
	SUBCASE("解放")
	{
		REQUIRE(modify.move_to_graveyard(host, {domain::Reason::RELEASE}));
	}
	CHECK(host.overlays().empty());
	CHECK(state::zone_of(a) == Zone::GRAVEYARD);
	CHECK(state::zone_of(b) == Zone::GRAVEYARD);
	CHECK(a.controller() == first);
	CHECK(b.controller() == second);
	const auto generation = state::CardRelation{a};
	REQUIRE(modify.move_to_extra_deck(host, {domain::Reason::RULE}));
	CHECK(generation.related());
}

TEST_CASE("flow::Xyz 印刷与叠放两种先后顺序均成立,限次只封叠放")
{
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue}).value();
	for (const bool overlay_first: {true, false})
	{
		const auto config = configuration();
		flow::MatchRecord record;
		flow::DuelSession session{90, cards, config, record};
		REQUIRE(checked_status(session.initialize()) == Status::IDLE);
		auto setup = session.snapshot().value();
		const auto own = prepare(setup);
		setup.state.cards.at(own[0]).code = nova;
		setup.state.cards.at(own[1]).code = nova;
		REQUIRE(session.restore(setup));
		const auto overlay = summon(own[7], infinity, 1, {own[0]}, Column::C1);
		const auto standard = summon(own[8], infinity, 0, {own[4], own[2], own[3]}, Column::C3);
		REQUIRE(checked_status(session.start(overlay_first ? overlay : standard)) == Status::IDLE);
		CHECK(session.snapshot()->state.limited_special_summons[0].size() == (overlay_first ? 1 : 0));
		flow::PlayerSession seat{session, first};
		const auto actions = seat.action_context().value();
		client::Session actor{90, first};
		REQUIRE(actor.apply({Status::IDLE, seat.view().value(), {}, actions}));
		REQUIRE(actor.special_summon_candidates().size() == 1);
		REQUIRE(actor.begin_special_summon(actor.special_summon_candidates().front()));
		const auto* draft = actor.special_summon_draft();
		REQUIRE(draft->route.has_value());
		CHECK(std::get<execution::XyzRequirement>(draft->routes[*draft->route].requirement).overlay != overlay_first);
		REQUIRE(checked_status(session.start(overlay_first ? standard : overlay)) == Status::IDLE);
		const auto after = session.snapshot().value();
		CHECK(after.state.limited_special_summons[0].size() == 1);
		CHECK(after.state.cards.at(own[8]).overlays == flow::handles_type{own[2], own[3], own[4]});
		CHECK(after.state.cards.at(own[7]).overlays == flow::handles_type{own[0]});
		CHECK(flow::MatchReplay::run(91, cards, record).value()->hash() == session.hash());
	}
}

TEST_CASE("flow::Xyz 奇妙超量在对方回合选择同名实例、手续、素材并重放")
{
	using Request = flow::DecisionRequest;
	using Indices = flow::DuelSession::indices_type;
	constexpr domain::CardCode wonder{73860462}, draw{70500002};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue, wonder, judgment, draw}).value();
	for (const auto player: {first, second})
	{
		SUBCASE(player == first ? "先手发动" : "后手发动")
		{
			const auto turn = domain::opponent_of(player);
			const auto side = std::to_underlying(player);
			const auto opponent = std::to_underlying(turn);
			auto config = configuration();
			config.first = turn;
			config.extra_decks[0].clear();
			config.extra_decks[side] = {infinity, infinity};
			flow::MatchRecord record;
			flow::DuelSession session{88, cards, config, record};
			REQUIRE(checked_status(session.initialize()) == Status::IDLE);
			auto setup = session.snapshot().value();
			const auto own = prepare(setup, player);
			const auto other = prepare(setup, turn, 0);
			auto& board = setup.state.cards;
			board.at(own[0]).code = nova;
			for (auto i = 1uz; i < 5; ++i)
			{
				board.at(own[i]).code = ufo;
			}
			board.at(own[5]).code = wonder;
			board.at(own[5]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
			board.at(other[0]).code = judgment;
			board.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
			bool overlay = true, chain_two = false, negate = false, cancel = false, single = false, empty = false;
			SUBCASE("叠放") {}
			SUBCASE("常规")
			{
				overlay = false;
			}
			SUBCASE("无效陷阱发动")
			{
				cancel = true;
			}
			SUBCASE("无效叠放召唤")
			{
				negate = true;
			}
			SUBCASE("无效常规召唤")
			{
				negate = true;
				overlay = false;
			}
			SUBCASE("连锁2叠放后抽卡")
			{
				chain_two = true;
			}
			SUBCASE("连锁2常规后抽卡")
			{
				chain_two = true;
				overlay = false;
			}
			SUBCASE("仅叠放可用")
			{
				single = true;
				board.at(own[1]).code = board.at(own[2]).code = blue;
			}
			SUBCASE("本席已用叠放仍可常规")
			{
				setup.state.limited_special_summons[side] = {infinity};
				single = true;
				overlay = false;
			}
			SUBCASE("对方使用叠放不限制本席")
			{
				setup.state.limited_special_summons[opponent] = {infinity};
			}
			SUBCASE("本席已用叠放且常规不足时不能发动")
			{
				setup.state.limited_special_summons[side] = {infinity};
				board.at(own[1]).code = board.at(own[2]).code = blue;
				empty = true;
			}
			if (chain_two)
			{
				board.at(other[1]).code = draw;
				board.at(other[1]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
			}
			REQUIRE(session.restore(setup));
			const flow::MatchReplay::Checkpoint checkpoint{record.steps.size() - 1, session.snapshot().value()};
			flow::PlayerSession actor{session, player}, observer{session, turn};
			const flow::DuelAction start = chain_two ? flow::DuelAction{flow::ActivateAction{other[1], {draw, 0}}} : flow::DuelAction{flow::AdvancePhaseAction{domain::Phase::END}};
			auto status = checked_status(session.start(start));
			if (empty)
			{
				CHECK(status == Status::IDLE);
				continue;
			}
			REQUIRE(status == Status::WAITING);
			const auto chain = std::get<Request::ChainResponseDecision>(session.pending()->payload);
			REQUIRE(chain.candidates.at(0).source == own[5]);
			CHECK(chain.length == (chain_two ? 1 : 0));
			REQUIRE(checked_status(actor.reply(session.pending()->id, {0})) == Status::WAITING);
			REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == other[0]);
			status = checked_status(observer.reply(session.pending()->id, cancel ? Indices{0} : Indices{}));
			if (cancel)
			{
				REQUIRE(status == Status::IDLE);
				CHECK(session.snapshot()->state.limited_special_summons == setup.state.limited_special_summons);
				CHECK(flow::MatchReplay::run(89, cards, record).value()->hash() == session.hash());
				continue;
			}
			REQUIRE(status == Status::WAITING);
			const auto extra = std::get<Request::CardSelectionDecision>(session.pending()->payload);
			REQUIRE(extra.candidates.size() == 2);
			REQUIRE_FALSE(observer.pending().value());
			REQUIRE(checked_status(actor.reply(session.pending()->id, {1})) == Status::WAITING);
			const auto chosen = record.steps.size() - 1;
			if (!single)
			{
				const auto pending = session.pending().value();
				const auto& routes = std::get<Request::XyzProcedureDecision>(pending.payload);
				REQUIRE(routes.candidates.size() == 2);
				CHECK(routes.card == extra.candidates[1]);
				CHECK_FALSE(routes.candidates[0].selection.requirement.overlay);
				CHECK(routes.candidates[1].selection.requirement.overlay);
				CHECK_FALSE(actor.reply(pending.id, {2}));
				CHECK_FALSE(actor.reply(pending.id, {0, 1}));
				CHECK_FALSE(observer.reply(pending.id, {1}));
				REQUIRE(checked_status(actor.reply(pending.id, {overlay ? 1uz : 0uz})) == Status::WAITING);
				CHECK_FALSE(actor.reply(pending.id, {0}));
			}
			const auto pending = session.pending().value();
			const auto& question = std::get<Request::XyzMaterialDecision>(pending.payload);
			CHECK(question.card == extra.candidates[1]);
			CHECK(question.route.index == (overlay ? 1 : 0));
			CHECK(question.selection.requirement.candidates.size() == (overlay ? 1 : 4));
			const auto before = session.hash();
			for (const auto& invalid: std::array{Indices{}, Indices{0, 0, 1}, Indices{99}, Indices{0, 1}})
			{
				CHECK_FALSE(actor.reply(pending.id, invalid));
				CHECK(session.hash() == before);
				CHECK(session.pending()->id == pending.id);
			}
			REQUIRE(checked_status(actor.reply(pending.id, overlay ? Indices{0} : Indices{2, 0, 1})) == Status::WAITING);
			const auto slots = std::get<Request::MonsterLocationDecision>(session.pending()->payload);
			REQUIRE(slots.candidates.size() == (overlay ? 3 : 5));
			CHECK(slots.candidates.front() == domain::AnyMonsterLocation{domain::MonsterLocation{overlay ? Column::C1 : Column::C2}});
			REQUIRE(checked_status(actor.reply(session.pending()->id, {slots.candidates.size() - 1})) == Status::WAITING);
			status = checked_status(actor.reply(session.pending()->id, {1}));
			if (!chain_two)
			{
				REQUIRE(status == Status::WAITING);
				REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == other[0]);
				status = checked_status(observer.reply(session.pending()->id, negate ? Indices{0} : Indices{}));
			}
			REQUIRE(status == Status::IDLE);
			const auto result = session.snapshot().value();
			const auto& summoned = result.state.cards.at(question.card);
			CHECK(result.state.player_boards[opponent].deck_zones.size() + chain_two == setup.state.player_boards[opponent].deck_zones.size());
			CHECK(result.state.limited_special_summons[opponent] == setup.state.limited_special_summons[opponent]);
			CHECK(result.state.limited_special_summons[side].size() == setup.state.limited_special_summons[side].size() + (overlay && !negate));
			CHECK(summoned.permanent_flags.contains(state::PermanentFlag::PROPERLY_SUMMONED) == !negate);
			const auto direct = overlay ? flow::handles_type{own[0]} : flow::handles_type{own[1], own[2], own[3]};
			if (negate)
			{
				CHECK(summoned.overlays.empty());
				for (const auto handle: direct)
				{
					CHECK(domain::zone_of(result.state.cards.at(handle).placement) == Zone::GRAVEYARD);
				}
			}
			else
			{
				CHECK(domain::position_of(summoned.placement) == Position::FACE_UP_DEFENSE);
				CHECK(summoned.summon_record.method == domain::SummonMethod::XYZ);
				CHECK(summoned.summon_record.materials == direct);
				CHECK(summoned.overlays == direct);
			}
			CHECK(flow::MatchReplay::run(89, cards, record).value()->hash() == session.hash());
			CHECK(flow::MatchReplay::run(90, cards, record, &checkpoint).value()->hash() == session.hash());
			std::get<flow::MatchRecord::Reply>(record.steps[chosen].input).indices = {0};
			const auto replay = flow::MatchReplay::run(91, cards, record);
			REQUIRE_FALSE(replay);
			CHECK(replay.error().step == chosen);
			CHECK(replay.error().reason == flow::MatchReplay::Mismatch::ORDER);
		}
	}
}

TEST_CASE("flow::Xyz 奇妙超量逐环重查,先处理的召唤只消耗本席的叠放手续")
{
	using Request = flow::DecisionRequest;
	constexpr domain::CardCode wonder{73860462}, moon{14087893};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue, wonder, moon}).value();
	auto config = configuration();
	config.first = second;
	config.extra_decks[0] = {infinity, infinity};
	config.hand_size = 7;
	flow::MatchRecord record;
	flow::DuelSession session{95, cards, config, record};
	REQUIRE(checked_status(session.initialize()) == Status::IDLE);
	auto setup = session.snapshot().value();
	const auto own = prepare(setup, first);
	const auto other = prepare(setup, second, 0);
	auto& board = setup.state.cards;
	board.at(own[0]).code = board.at(own[1]).code = nova;
	board.at(own[5]).code = wonder;
	board.at(own[5]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
	const flow::AdvancePhaseAction end{domain::Phase::END};
	const auto answer = [&](flow::DuelSession::indices_type indices)
	{
		const auto pending = session.pending().value();
		return checked_status(session.reply(pending.player, pending.id, std::move(indices)));
	};

	SUBCASE("月之书使唯一一组素材不足,没有额外卡或素材待答")
	{
		board.at(own[0]).code = board.at(own[1]).code = blue;
		board.at(other[0]).code = moon;
		board.at(other[0]).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(end)) == Status::WAITING);
		if (session.pending()->player == second)
		{
			REQUIRE(answer({}) == Status::WAITING);
		}
		REQUIRE(session.pending()->player == first);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(session.pending()->player == second);
		REQUIRE(answer({0}) == Status::WAITING);
		const auto targets = std::get<Request::CardSelectionDecision>(session.pending()->payload);
		const auto it = std::ranges::find(targets.candidates, own[2]);
		REQUIRE(it != targets.candidates.end());
		REQUIRE(answer({static_cast<std::size_t>(it - targets.candidates.begin())}) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(domain::position_of(result.state.cards.at(own[2]).placement) == Position::FACE_DOWN_DEFENSE);
		CHECK(result.state.limited_special_summons[0].empty());
	}
	SUBCASE("同链两张奇妙超量,第二环叠放后第一环只剩常规手续")
	{
		// 回合玩家留六张手牌,结束阶段无需进入手牌调整。
		board.at(other[0]).placement = domain::MonsterPlacement{Column::C1, Position::FACE_UP_ATTACK};
		board.at(own[6]).code = wonder;
		board.at(own[6]).placement = domain::SpellTrapPlacement{Column::C2, Position::FACE_DOWN_DEFENSE};
		REQUIRE(session.restore(setup));
		REQUIRE(checked_status(session.start(end)) == Status::WAITING);
		REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).candidates.size() == 2);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).length == 1);
		REQUIRE(answer({0}) == Status::WAITING);
		const auto extra = std::get<Request::CardSelectionDecision>(session.pending()->payload);
		REQUIRE(extra.candidates.size() == 2);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(std::get<Request::XyzProcedureDecision>(session.pending()->payload).candidates.size() == 2);
		REQUIRE(answer({1}) == Status::WAITING);
		REQUIRE(std::get<Request::XyzMaterialDecision>(session.pending()->payload).selection.requirement.overlay);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates.size() == 1);
		REQUIRE(answer({0}) == Status::WAITING);
		const auto standard = std::get<Request::XyzMaterialDecision>(session.pending()->payload);
		CHECK_FALSE(standard.selection.requirement.overlay);
		REQUIRE(answer({0, 1, 2}) == Status::WAITING);
		REQUIRE(answer({0}) == Status::WAITING);
		REQUIRE(answer({0}) == Status::IDLE);
		const auto result = session.snapshot().value();
		CHECK(result.state.limited_special_summons[0] == std::vector{infinity});
		CHECK(result.state.limited_special_summons[1].empty());
		CHECK(result.state.cards.at(extra.candidates[0]).overlays == flow::handles_type{own[0]});
		CHECK(result.state.cards.at(extra.candidates[1]).overlays == flow::handles_type{own[2], own[3], own[4]});
		REQUIRE(session.restore(result));
		CHECK(session.snapshot()->state.limited_special_summons == result.state.limited_special_summons);
		REQUIRE(checked_status(session.start(end)) == Status::IDLE);
		REQUIRE(session.snapshot()->phase == domain::Phase::END);
		CHECK(session.snapshot()->state.limited_special_summons == result.state.limited_special_summons);
		REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{})) == Status::IDLE);
		const auto next = session.snapshot().value();
		CHECK(next.turn_player == first);
		CHECK(next.state.limited_special_summons[0].empty());
		CHECK(next.state.limited_special_summons[1].empty());
	}
	CHECK(flow::MatchReplay::run(96, cards, record).value()->hash() == session.hash());
}

TEST_CASE("flow::Xyz 同回合第二张奇妙超量能否再次叠放取决于首次召唤是否成功")
{
	using Request = flow::DecisionRequest;
	using Indices = flow::DuelSession::indices_type;
	constexpr domain::CardCode wonder{73860462};
	const test::TestEnvironment environment{std::array{std::filesystem::path{CG_TEST_CARDS_DIR}, std::filesystem::path{CG_CARDS_DIR}}};
	const auto cards = environment.library.build(std::array{infinity, nova, ufo, blue, wonder, judgment}).value();
	for (const auto player: {first, second})
	{
		for (const bool negate: {false, true})
		{
			CAPTURE(player);
			CAPTURE(negate);
			const auto side = std::to_underlying(player);
			const auto turn = domain::opponent_of(player);
			auto config = configuration();
			config.first = turn;
			config.extra_decks[0].clear();
			config.extra_decks[side] = {infinity, infinity};
			flow::MatchRecord record;
			flow::DuelSession session{97, cards, config, record};
			REQUIRE(session.initialize());
			auto setup = session.snapshot().value();
			const auto own = prepare(setup, player, 2);
			const auto trap = prepare(setup, turn, 0).front();
			auto& board = setup.state.cards;
			for (auto i = 0uz; i < 2; ++i)
			{
				board.at(own[i]).code = nova;
				board.at(own[i + 2]).code = wonder;
				board.at(own[i + 2]).placement = domain::SpellTrapPlacement{domain::field_columns[i], Position::FACE_DOWN_DEFENSE};
			}
			board.at(trap).code = judgment;
			board.at(trap).placement = domain::SpellTrapPlacement{Column::C1, Position::FACE_DOWN_DEFENSE};
			REQUIRE(session.restore(setup));
			const auto answer = [&](const domain::Player seat, Indices indices)
			{
				return checked_status(session.reply(seat, session.pending()->id, std::move(indices)));
			};
			REQUIRE(checked_status(session.start(flow::AdvancePhaseAction{domain::Phase::END})) == Status::WAITING);
			REQUIRE(answer(player, {0}) == Status::WAITING);
			REQUIRE(answer(turn, {}) == Status::WAITING);
			// 第二张先不连锁,等待第一张的召唤结果。
			REQUIRE(answer(player, {}) == Status::WAITING);
			const auto summon_one = [&](const std::size_t count)
			{
				REQUIRE(std::get<Request::CardSelectionDecision>(session.pending()->payload).candidates.size() == count);
				REQUIRE(answer(player, {0}) == Status::WAITING);
				const auto material = std::get<Request::XyzMaterialDecision>(session.pending()->payload);
				REQUIRE(material.selection.requirement.overlay);
				REQUIRE(material.selection.requirement.candidates.size() == count);
				REQUIRE(answer(player, {0}) == Status::WAITING);
				REQUIRE(answer(player, {0}) == Status::WAITING);
				return answer(player, {0});
			};
			REQUIRE(summon_one(2) == Status::WAITING);
			const auto status = answer(turn, negate ? Indices{0} : Indices{});
			if (negate)
			{
				REQUIRE(status == Status::WAITING);
				REQUIRE(std::get<Request::ChainResponseDecision>(session.pending()->payload).candidates.at(0).source == own[3]);
				REQUIRE(answer(player, {0}) == Status::WAITING);
				REQUIRE(summon_one(1) == Status::IDLE);
			}
			else
			{
				REQUIRE(status == Status::IDLE);
			}
			const auto result = session.snapshot().value();
			CHECK(result.state.limited_special_summons[side] == std::vector{infinity});
			CHECK(domain::zone_of(result.state.cards.at(own[3]).placement) == (negate ? Zone::GRAVEYARD : Zone::SPELL_TRAP));
			CHECK(flow::MatchReplay::run(98, cards, record).value()->hash() == session.hash());
		}
	}
}
