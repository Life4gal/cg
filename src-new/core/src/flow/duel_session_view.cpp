#include <cg/flow/duel_session.hpp>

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
		[[nodiscard]] auto unsupported_view() -> std::unexpected<Rejection>
		{
			return fail(domain::RejectReason::UNSUPPORTED_DECISION_VIEW, "unsupported decision or candidate location");
		}

		class DeckCandidate
		{
		public:
			domain::CardCode code;
			Handle handle;
			std::size_t index;
		};

		// 同一等待点的查询和答复使用相同排序,句柄只在权威端区分同名实例
		[[nodiscard]] auto deck_candidates(const HandleTable& handles, const execution::CardSelectionDecision& question) -> std::optional<std::vector<DeckCandidate>>
		{
			std::vector<DeckCandidate> result;
			result.reserve(question.candidates.size());
			for (const auto card: question.candidates)
			{
				const auto& instance = card.get();
				const auto code = instance.code();
				const auto handle = handles.handle_of(card);
				if (instance.controller() != question.player || state::zone_of(instance) != domain::Zone::DECK || !code || !handle)
				{
					return std::nullopt;
				}
				result.push_back({.code = *code, .handle = *handle, .index = result.size()});
			}

			std::ranges::sort(
				result,
				[](const DeckCandidate& lhs, const DeckCandidate& rhs) noexcept -> bool
				{
					return lhs.code == rhs.code ? lhs.handle < rhs.handle : lhs.code < rhs.code;
				}
			);
			return result;
		}

		// 区域下标遵循PlayerViewBuilder的查询顺序,同名卡按实例区分
		[[nodiscard]] auto locate(const state::Query& query, const domain::Player viewer, const state::reference_slot_type card) -> std::optional<CardLocation>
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

		[[nodiscard]] auto action_candidate(const Duel& duel, const state::Query& query, const domain::Player player, const CatalogActionPayload& action) -> std::optional<PlayerActionView::Candidate>
		{
			const auto location = [&](const Handle handle) -> std::optional<CardLocation>
			{
				const auto card = duel.handles().resolve(handle);
				return card ? locate(query, player, *card) : std::nullopt;
			};

			return std::visit(
				utility::Overloaded
				{
						[](const AdvancePhaseAction& advance) -> std::optional<PlayerActionView::Candidate>
						{
							return PlayerActionView::AdvancePhase{};
						},
						[&](const DeclareAttackAction& attack) -> std::optional<PlayerActionView::Candidate>
						{
							const auto attacker = location(attack.attacker);
							const auto target = attack.target ? location(*attack.target) : std::nullopt;
							if (!attacker || (attack.target && !target))
							{
								return std::nullopt;
							}
							return PlayerActionView::DeclareAttack{.attacker = *attacker, .target = target};
						},
						[&]<typename Action>(const Action& choice) -> std::optional<PlayerActionView::Candidate>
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

		// 空闲时由回合玩家操作
		// 查询与提交共用同一顺序,过滤后再按玩家下标选择
		[[nodiscard]] auto available_actions(const Duel& duel, const domain::Player player, const CatalogAction action) -> std::vector<CatalogEntry>
		{
			if (player != duel.turn().turn_player() || !std::ranges::contains(duel.catalog(), action))
			{
				return {};
			}

			auto entries = duel.expand(action);
			std::erase_if(
				entries,
				[](const CatalogEntry& entry) noexcept -> bool
				{
					return !entry.available;
				}
			);
			return entries;
		}

		[[nodiscard]] auto decision_payload(const Duel& duel, const execution::Decision& decision) -> std::optional<PlayerDecisionView::Payload>
		{
			const state::Query query{duel.state()};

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
							PlayerDecisionView::ChainResponseDecision result{.length = question.length, .speed = question.speed, .candidates = {}};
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
							if (question.kind == execution::CardSelectionKind::OWN_DECK_SEARCH)
							{
								const auto ordered = deck_candidates(duel.handles(), question);
								if (!ordered)
								{
									return std::nullopt;
								}

								return PlayerDecisionView::DeckSelectionDecision
								{
										.min = question.min,
										.max = question.max,
										.candidates = *ordered | std::views::transform(&DeckCandidate::code) | std::ranges::to<std::vector<domain::CardCode>>(),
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

								result.candidates.push_back(*location);
							}

							return result;
						},
						[&](const execution::MonsterLocationDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto card = locate(query, question.player, question.card);
							if (!card)
							{
								return std::nullopt;
							}

							return PlayerDecisionView::MonsterLocationDecision{.card = *card, .candidates = {question.candidates.begin(), question.candidates.end()}};
						},
						[&](const execution::MonsterPositionDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							const auto card = locate(query, question.player, question.card);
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

	auto DuelSession::resolve_action(const domain::Player player, const CatalogId& id, const std::size_t index) const noexcept -> result_type<CatalogActionPayload>
	{
		if (action_)
		{
			return detail::busy();
		}
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}
		if (id.session != id_.session || id.revision != catalog_revision_)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid catalog id");
		}

		auto entries = available_actions(duel_, player, id.action);
		if (index >= entries.size())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid catalog choice");
		}

		auto& action = entries[index].action;
		if (!action_candidate(duel_, state::Query{duel_.state()}, player, action))
		{
			return unsupported_view();
		}

		return std::move(action);
	}

	auto DuelSession::resolve_reply(const domain::Player player, const DecisionId id, std::vector<std::size_t>& indices) const noexcept -> result_type<>
	{
		const auto& question = wait_.question();
		if (id != id_ || !question || detail::respondent(*question) != player)
		{
			return detail::invalid_reply();
		}

		if (const auto* selection = std::get_if<execution::CardSelectionDecision>(&*question);
			selection && selection->kind == execution::CardSelectionKind::OWN_DECK_SEARCH)
		{
			const auto ordered = deck_candidates(duel_.handles(), *selection);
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
		else if (!decision_payload(duel_, *question))
		{
			return unsupported_view();
		}

		return {};
	}

	auto DuelSession::expand_view(const PlayerViewBuilder& builder, const CatalogAction action) const noexcept -> result_type<std::optional<PlayerActionView>>
	{
		if (action_)
		{
			return detail::busy();
		}
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		const state::Query query{duel_.state()};

		const auto player = builder.viewer();
		const auto entries = available_actions(duel_, player, action);
		if (entries.empty())
		{
			return std::nullopt;
		}

		PlayerActionView view{.id = {.session = id_.session, .revision = catalog_revision_, .action = action}, .player = player, .candidates = {}};
		view.candidates.reserve(entries.size());

		for (const auto& entry: entries)
		{
			auto candidate = action_candidate(duel_, query, player, entry.action);
			if (!candidate)
			{
				return unsupported_view();
			}
			view.candidates.push_back(*std::move(candidate));
		}

		return view;
	}

	auto DuelSession::start_view(const domain::Player player, const CatalogId& id, const std::size_t index) noexcept -> progress_result_type
	{
		auto action = resolve_action(player, id, index);
		if (!action)
		{
			return std::unexpected{std::move(action.error())};
		}

		return start_resolved(*std::move(action));
	}

	auto DuelSession::pending_view(const PlayerViewBuilder& builder) const noexcept -> result_type<std::optional<PlayerDecisionView>>
	{
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		const auto& question = wait_.question();
		if (!question || detail::respondent(*question) != builder.viewer())
		{
			return std::nullopt;
		}

		auto payload = decision_payload(duel_, *question);
		if (!payload)
		{
			return unsupported_view();
		}

		return PlayerDecisionView{.id = id_, .player = builder.viewer(), .payload = *std::move(payload)};
	}

	auto DuelSession::player_view(PlayerViewBuilder& builder, const std::span<const execution::Disclosure> disclosures) const noexcept -> result_type<PlayerView>
	{
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return builder.build(duel_, disclosures);
	}

	auto DuelSession::reply_view(const domain::Player player, const DecisionId id, std::vector<std::size_t> indices) noexcept -> progress_result_type
	{
		if (auto mapped = resolve_reply(player, id, indices);
			!mapped)
		{
			return std::unexpected{std::move(mapped.error())};
		}
		return reply(player, id, std::move(indices));
	}
}
