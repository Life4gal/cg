#include <cg/flow/player_session.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/state/field.hpp>
#include <cg/state/query.hpp>
#include <cg/flow/detail/session.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] auto unsupported_view() noexcept -> std::unexpected<Rejection>
		{
			return fail(domain::RejectReason::UNSUPPORTED_DECISION_VIEW, "unsupported decision or candidate location");
		}

		// 区域下标遵循PlayerViewBuilder的查询顺序,同名卡按实例区分
		[[nodiscard]] auto locate(const state::Query& query, const domain::Player viewer, const state::reference_slot_type card) noexcept -> std::optional<CardLocation>
		{
			const auto& instance = card.get();
			const auto player = instance.controller();
			const auto zone = state::zone_of(instance);

			if (state::is_field_zone(instance))
			{
				const auto shared = zone == domain::Zone::EXTRA_MONSTER;
				return CardLocation
				{
						.player = shared ? std::nullopt : std::optional{player},
						.zone = zone,
						.column = domain::column_of(instance.placement()),
						.index = std::nullopt,
				};
			}

			if (zone != domain::Zone::GRAVEYARD && !(zone == domain::Zone::HAND && player == viewer))
			{
				return std::nullopt;
			}

			const auto cards = query.collect_zone_card(player, zone);
			const auto found = std::ranges::find(cards, card);

			if (found == cards.end())
			{
				return std::nullopt;
			}

			return CardLocation
			{
					.player = player,
					.zone = zone,
					.column = std::nullopt,
					.index = static_cast<std::size_t>(found - cards.begin()),
			};
		}

		class SearchCandidate
		{
		public:
			std::optional<CardLocation> hand;
			domain::CardCode code;
			Handle handle;
			execution::CardSelectionDecision::size_type index;

			[[nodiscard]] auto view() const noexcept -> PlayerDecisionView::SelectionCard
			{
				if (hand)
				{
					return *hand;
				}

				return PlayerDecisionView::DeckCard{code};
			}
		};

		using search_candidates_type = std::vector<SearchCandidate>;

		// 查询和答复共用排序规则,先按手牌位置,再按卡密,句柄只在权威端区分同名实例
		[[nodiscard]] auto search_candidates(const Duel& duel, const execution::CardSelectionDecision& question) noexcept -> std::optional<search_candidates_type>
		{
			const state::Query query{duel.state()};

			search_candidates_type result;
			result.reserve(question.candidates.size());
			for (const auto card: question.candidates)
			{
				const auto& instance = card.get();
				const auto code = instance.code();
				const auto handle = duel.handles().handle_of(card);
				if (instance.controller() != question.player || !code || !handle)
				{
					return std::nullopt;
				}

				std::optional<CardLocation> hand;
				if (const auto zone = state::zone_of(instance);
					zone == domain::Zone::HAND && question.kind == execution::CardSelectionKind::OWN_HAND_OR_DECK)
				{
					hand = locate(query, question.player, card);
					if (!hand)
					{
						return std::nullopt;
					}
				}
				else if (zone != domain::Zone::DECK)
				{
					return std::nullopt;
				}

				result.push_back({.hand = hand, .code = *code, .handle = *handle, .index = result.size()});
			}

			std::ranges::sort(
				result,
				[](const SearchCandidate& lhs, const SearchCandidate& rhs) noexcept -> bool
				{
					if (lhs.hand || rhs.hand)
					{
						return lhs.hand && (!rhs.hand || lhs.hand->index < rhs.hand->index);
					}
					return lhs.code == rhs.code ? lhs.handle < rhs.handle : lhs.code < rhs.code;
				}
			);
			return result;
		}

		[[nodiscard]] auto action_candidate(
			const Duel& duel,
			const state::Query& query,
			const domain::Player player,
			const CatalogActionPayload& action
		) noexcept -> std::optional<PlayerActionView::Candidate>
		{
			const auto location = [&](const Handle handle) -> std::optional<CardLocation>
			{
				const auto card = duel.handles().resolve(handle);
				return card ? locate(query, player, *card) : std::nullopt;
			};

			return std::visit(
				utility::Overloaded
				{
						[](const AdvancePhaseAction& advance) noexcept -> std::optional<PlayerActionView::Candidate>
						{
							return PlayerActionView::AdvancePhase{.destination = advance.destination};
						},
						[&](const DeclareAttackAction& attack) noexcept -> std::optional<PlayerActionView::Candidate>
						{
							const auto attacker = location(attack.attacker);
							const auto target = attack.target ? location(*attack.target) : std::nullopt;
							if (!attacker || (attack.target && !target))
							{
								return std::nullopt;
							}

							return PlayerActionView::DeclareAttack{.attacker = *attacker, .target = target};
						},
						[&]<typename Action>(const Action& choice) noexcept -> std::optional<PlayerActionView::Candidate>
						{
							const auto source = duel.handles().resolve(choice.card);
							if (!source || source->get().controller() != player)
							{
								return std::nullopt;
							}

							const auto card = locate(query, player, *source);
							if (!card)
							{
								return std::nullopt;
							}

							if constexpr (std::is_same_v<Action, NormalSummonAction> || std::is_same_v<Action, SetSummonAction>)
							{
								PlayerActionView::Summon summon{.card = *card, .column = choice.column, .tributes = {}};
								for (const auto handle: choice.tributes)
								{
									const auto tribute = location(handle);
									if (!tribute)
									{
										return std::nullopt;
									}
									summon.tributes.push_back(*tribute);
								}

								return summon;
							}
							else if constexpr (std::is_same_v<Action, FlipSummonAction>)
							{
								return PlayerActionView::FlipSummon{.card = *card};
							}
							else if constexpr (std::is_same_v<Action, ChangePositionAction>)
							{
								return PlayerActionView::ChangePosition{.card = *card, .position = choice.position};
							}
							else if constexpr (std::is_same_v<Action, ActivateAction>)
							{
								return PlayerActionView::Activate{.card = *card, .effect = choice.effect};
							}
							else if constexpr (std::is_same_v<Action, SetSpellTrapAction>)
							{
								return PlayerActionView::SetSpellTrap{.card = *card, .placement = choice.placement};
							}
							else
							{
								std::unreachable();
							}
						},
				},
				action
			);
		}

		template<typename Locations>
		[[nodiscard]] auto field_locations(
			const domain::Player player,
			const domain::Zone zone,
			const Locations& locations
		) noexcept -> PlayerDecisionView::FieldLocationDecision::candidates_type
		{
			PlayerDecisionView::FieldLocationDecision::candidates_type candidates;
			candidates.reserve(locations.size());

			for (const auto location: locations)
			{
				candidates.push_back({.player = player, .zone = zone, .column = location.column, .index = std::nullopt});
			}

			return candidates;
		}

		[[nodiscard]] auto decision_payload(const Duel& duel, const execution::Decision& decision) noexcept -> std::optional<PlayerDecisionView::Payload>
		{
			const state::Query query{duel.state()};

			const auto summon_card = [&](const auto& question) noexcept -> std::optional<PlayerDecisionView::SelectionCard>
			{
				if (question.card.reveals_deck_card(question.player))
				{
					const auto code = question.card.instance().code();
					if (!code)
					{
						return std::nullopt;
					}
					return PlayerDecisionView::DeckCard{*code};
				}

				return locate(query, question.player, question.card);
			};

			return std::visit<std::optional<PlayerDecisionView::Payload>>(
				utility::Overloaded
				{
						[&](const execution::TriggerOrderDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							PlayerDecisionView::TriggerOrderDecision result{.optional = question.optional, .candidates = {}};
							result.candidates.reserve(question.candidates.size());

							for (const auto& trigger: question.candidates)
							{
								const auto card = trigger.source.card;
								const auto source = locate(query, question.player, card);
								const auto code = card.get().code();

								if (!source || !code || card.get().controller() != question.player)
								{
									return std::nullopt;
								}

								const auto& window = trigger.window;
								PlayerDecisionView::TriggerOrderDecision::Choice choice
								{
										.source = *source,
										.effect = {.code = *code, .index = trigger.source.index},
										.event = window.source,
										.chain_link = window.chain_link,
										.player = std::nullopt,
										.amount = std::nullopt,
								};
								if (const auto* event = std::get_if<domain::EventCode>(&window.source);
									event &&
									(
										*event == domain::EventCode::CARD_DRAWN ||
										*event == domain::EventCode::BATTLE_DAMAGE ||
										*event == domain::EventCode::EFFECT_DAMAGE ||
										*event == domain::EventCode::RECOVERED
									)
								)
								{
									choice.player = window.payload.player;
									choice.amount = window.payload.amount;
								}

								// 同一效果可能匹配多批事件,摘要无法区分时保留整组等待,避免误选或改变权威下标
								if (std::ranges::contains(result.candidates, choice))
								{
									return std::nullopt;
								}

								result.candidates.push_back(std::move(choice));
							}

							return result;
						},
						[&](const execution::ChainResponseDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							PlayerDecisionView::ChainResponseDecision result{.length = question.length, .speed = question.speed, .has_hint = question.has_hint, .candidates = {}};
							result.candidates.reserve(question.candidates.size());

							for (const auto& choice: question.candidates)
							{
								const auto source = locate(query, question.player, choice.source);
								if (!source || choice.source.get().controller() != question.player)
								{
									return std::nullopt;
								}

								result.candidates.push_back({.source = *source, .effect = choice.effect, .speed = choice.speed});
							}

							return result;
						},
						[&](const execution::AttackReplayDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto attacker = locate(query, question.player, question.attacker);
							if (!attacker)
							{
								return std::nullopt;
							}

							PlayerDecisionView::AttackReplayDecision result{.attacker = *attacker, .candidates = {}};
							result.candidates.reserve(question.candidates.size());

							for (const auto& choice: question.candidates)
							{
								if (const auto* monster = std::get_if<execution::AttackMonster>(&choice))
								{
									const auto target = locate(query, question.player, monster->target);
									if (!target)
									{
										return std::nullopt;
									}

									result.candidates.emplace_back(*target);
								}
								else if (std::holds_alternative<execution::DirectAttack>(choice))
								{
									result.candidates.emplace_back(execution::DirectAttack{});
								}
								else
								{
									result.candidates.emplace_back(execution::CancelAttack{});
								}
							}

							return result;
						},
						[&](const execution::CardSelectionDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							if (question.allows_deck_search())
							{
								const auto ordered = search_candidates(duel, question);
								if (!ordered)
								{
									return std::nullopt;
								}

								return PlayerDecisionView::CardSelectionDecision
								{
										.min = question.min,
										.max = question.max,
										.candidates = *ordered | std::views::transform(&SearchCandidate::view) | std::ranges::to<PlayerDecisionView::CardSelectionDecision::candidates_type>(),
								};
							}

							PlayerDecisionView::CardSelectionDecision result{.min = question.min, .max = question.max, .candidates = {}};
							result.candidates.reserve(question.candidates.size());

							for (const auto card: question.candidates)
							{
								const auto location = locate(query, question.player, card);
								if (!location)
								{
									return std::nullopt;
								}

								result.candidates.emplace_back(*location);
							}

							return result;
						},
						[&](const execution::MonsterLocationDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto card = summon_card(question);
							if (!card)
							{
								return std::nullopt;
							}

							return PlayerDecisionView::FieldLocationDecision
							{
									.card = *card,
									.candidates = field_locations(question.player, domain::Zone::MONSTER, question.candidates),
							};
						},
						[&](const execution::SpellTrapLocationDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto card = locate(query, question.player, question.card);
							if (!card)
							{
								return std::nullopt;
							}

							return PlayerDecisionView::FieldLocationDecision
							{
									.card = *card,
									.candidates = field_locations(question.player, domain::Zone::SPELL_TRAP, question.candidates),
							};
						},
						[&](const execution::MonsterPositionDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto card = summon_card(question);
							if (!card)
							{
								return std::nullopt;
							}

							return PlayerDecisionView::MonsterPositionDecision{.card = *card, .candidates = {question.candidates.begin(), question.candidates.end()}};
						},
				},
				decision
			);
		}
	}

	// 展开与下标提交使用同一轮目录和过滤顺序,只接受本席的可用动作
	auto PlayerSession::available_actions(const CatalogId& id) const noexcept -> result_type<CatalogEntries>
	{
		const auto& session = session_.get();

		const auto catalog = session.catalog();
		if (!catalog)
		{
			return std::unexpected{catalog.error()};
		}

		if (id.session != session.id_.session || id.revision != session.catalog_revision_)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid catalog id");
		}
		if (builder_.viewer() != session.duel_.turn().turn_player() || !std::ranges::contains(*catalog, id.action))
		{
			return CatalogEntries{};
		}

		auto entries = session.duel_.expand(id.action);
		std::erase_if(
			entries,
			[](const CatalogEntry& entry) noexcept -> bool
			{
				return !entry.available;
			}
		);

		return entries;
	}

	auto PlayerSession::start_summon(const CatalogId& id, const PlayerActionView::Summon& summon) noexcept -> progress_result_type
	{
		auto& session = session_.get();
		const auto& duel = session.duel_;
		const auto player = builder_.viewer();

		if (session.action_)
		{
			return detail::busy();
		}
		if (!duel.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}
		if (id.session != session.id_.session || id.revision != session.catalog_revision_ || !is_normal_summon(id.action) ||
		    player != duel.turn().turn_player() || summon.card.player != player || !summon.valid_locations())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid summon request");
		}

		const state::Query query{duel.state()};

		const auto hand = query.collect_zone_card(player, domain::Zone::HAND);
		const auto index = *summon.card.index;
		const auto card = index < hand.size() ? duel.handles().handle_of(hand[index]) : std::nullopt;
		if (!card)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid hand position");
		}

		// 共享格位按实际控制者排序,玩家提交的先后顺序不进入权威记录
		state::reference_slots_type materials;
		materials.reserve(summon.tributes.size());
		for (const auto& location: summon.tributes)
		{
			const auto tribute =
					location.zone == domain::Zone::MONSTER
						? query.select_location_card(*location.player, domain::MonsterLocation{*location.column})
						: query.select_location_card(player, domain::ExtraMonsterLocation{*location.column});
			if (!tribute)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute position");
			}

			materials.emplace_back(*tribute);
		}

		std::ranges::sort(
			materials,
			{},
			[player](const state::reference_slot_type tribute) noexcept -> execution::NormalSummonTribute
			{
				return execution::normal_summon_tribute(player, tribute);
			}
		);

		handles_type tributes;
		tributes.reserve(materials.size());
		for (const auto material: materials)
		{
			const auto handle = duel.handles().handle_of(material);
			if (!handle)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute handle");
			}
			tributes.push_back(*handle);
		}

		if (id.action == CatalogAction::NORMAL_SUMMON)
		{
			return session.start_mapped(NormalSummonAction{.card = *card, .column = summon.column, .tributes = std::move(tributes)});
		}

		return session.start_mapped(SetSummonAction{.card = *card, .column = summon.column, .tributes = std::move(tributes)});
	}

	PlayerSession::PlayerSession(DuelSession& session, const domain::Player player) noexcept
		: session_{session},
		  builder_{player} {}

	auto PlayerSession::view(const std::span<const execution::Disclosure> disclosures) noexcept -> result_type<PlayerView>
	{
		const auto& session = session_.get();

		if (!session.duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return builder_.build(session.duel_, disclosures);
	}

	auto PlayerSession::reset() noexcept -> void
	{
		builder_.reset();
	}

	auto PlayerSession::action_context() const noexcept -> std::optional<ActionContext>
	{
		const auto& session = session_.get();
		const auto& duel = session.duel_;
		const auto player = builder_.viewer();

		if (session.current_status() != SessionStatus::IDLE || duel.turn().turn_player() != player)
		{
			return std::nullopt;
		}

		ActionContext context
		{
				.session = session.id_.session,
				.revision = session.catalog_revision_,
				.normal_summon_remaining = duel.normal_summon_remaining(),
				.normal_summons = {},
		};
		if (!context.normal_summon_remaining || !domain::is_main_phase(duel.turn().phase()))
		{
			return context;
		}

		// 与PlayerViewBuilder按同一顺序读取手牌,只求有效要求,不枚举祭品和落点
		const auto hand = state::Query{duel.state()}.collect_zone_card(player, domain::Zone::HAND);
		const auto rules = duel.normal_summon_rules();

		context.normal_summons.reserve(hand.size());
		for (const auto card: hand)
		{
			auto& requirements = context.normal_summons.emplace_back();
			if (!rules.eligible(card))
			{
				continue;
			}

			// 当前通常召唤只能使用场上的怪兽,仅投影实际支持的来源
			requirements = duel.normal_summon_requirements(card);
			std::ranges::for_each(
				requirements,
				[](execution::NormalSummonRequirement& requirement) noexcept -> void
				{
					requirement.sources.intersect_with({domain::SummonMaterialSource::FIELD, domain::SummonMaterialSource::OPPONENT_FIELD});
				}
			);
		}

		return context;
	}

	auto PlayerSession::expand(const CatalogAction action) const noexcept -> result_type<std::optional<PlayerActionView>>
	{
		const auto& session = session_.get();

		const CatalogId id{.session = session.id_.session, .revision = session.catalog_revision_, .action = action};
		const auto entries = available_actions(id);
		if (!entries)
		{
			return std::unexpected{entries.error()};
		}
		if (entries->empty())
		{
			return std::nullopt;
		}

		const state::Query query{session.duel_.state()};

		const auto player = builder_.viewer();
		PlayerActionView view{.id = id, .player = player, .candidates = {}};
		view.candidates.reserve(entries->size());
		for (const auto& entry: *entries)
		{
			auto candidate = action_candidate(session.duel_, query, player, entry.action);
			if (!candidate)
			{
				return unsupported_view();
			}
			view.candidates.push_back(*std::move(candidate));
		}

		return view;
	}

	// ReSharper disable once CppMemberFunctionMayBeConst
	auto PlayerSession::start(const CatalogId& id, const PlayerActionInput& input) noexcept -> progress_result_type
	{
		if (const auto* summon = std::get_if<PlayerActionView::Summon>(&input))
		{
			return start_summon(id, *summon);
		}

		const auto index = std::get<index_type>(input);
		auto& session = session_.get();

		auto entries = available_actions(id);
		if (!entries)
		{
			return std::unexpected{std::move(entries.error())};
		}
		if (index >= entries->size())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid catalog choice");
		}

		auto& action = (*entries)[index].action;
		if (!action_candidate(session.duel_, state::Query{session.duel_.state()}, builder_.viewer(), action))
		{
			return unsupported_view();
		}

		return session.start_mapped(std::move(action));
	}

	auto PlayerSession::pending() const noexcept -> result_type<std::optional<PlayerDecisionView>>
	{
		const auto& session = session_.get();

		if (!session.duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		const auto& question = session.wait_.question();
		if (!question || question->player() != builder_.viewer())
		{
			return std::nullopt;
		}

		auto payload = decision_payload(session.duel_, *question);
		if (!payload)
		{
			return unsupported_view();
		}

		return PlayerDecisionView{.id = session.id_, .player = builder_.viewer(), .payload = *std::move(payload)};
	}

	// ReSharper disable once CppMemberFunctionMayBeConst
	auto PlayerSession::reply(const DecisionId id, indices_type indices) noexcept -> progress_result_type
	{
		auto& session = session_.get();

		const auto player = builder_.viewer();
		const auto& question = session.wait_.question();
		if (id != session.id_ || !question || question->player() != player)
		{
			return detail::invalid_reply();
		}

		if (const auto* selection = std::get_if<execution::CardSelectionDecision>(&*question);
			selection && selection->allows_deck_search())
		{
			const auto ordered = search_candidates(session.duel_, *selection);
			if (!ordered)
			{
				return unsupported_view();
			}

			for (auto& index: indices)
			{
				if (index >= ordered->size())
				{
					return detail::invalid_reply();
				}

				index = (*ordered)[index].index;
			}
		}
		else if (!decision_payload(session.duel_, *question))
		{
			return unsupported_view();
		}

		return session.reply(player, id, std::move(indices));
	}
}
