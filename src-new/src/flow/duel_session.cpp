#include <cg/flow/duel_session.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>
#include <cg/state/field.hpp>
#include <cg/state/query.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] constexpr auto busy() noexcept -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::ALREADY_PERFORMED, .detail = "an action is waiting for a decision"}};
		}

		[[nodiscard]] auto invalid_reply() -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "invalid decision reply"}};
		}

		[[nodiscard]] auto unsupported_view() -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::UNSUPPORTED_DECISION_VIEW, .detail = "unsupported decision or candidate location"}};
		}

		[[nodiscard]] auto respondent(const execution::Decision& decision) noexcept -> domain::Player
		{
			return std::visit(
				[](const auto& question) noexcept -> domain::Player
				{
					return question.player;
				},
				decision
			);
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
		[[nodiscard]] auto locate(const state::Query& query, const domain::Player viewer, const state::reference_slot_type card) -> std::optional<PlayerDecisionView::CardLocation>
		{
			const auto& instance = card.get();
			const auto player = instance.controller();
			const auto zone = state::zone_of(instance);

			if (state::is_field_zone(instance))
			{
				const auto shared = zone == domain::Zone::EXTRA_MONSTER;
				return PlayerDecisionView::CardLocation{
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

			return PlayerDecisionView::CardLocation
			{
					.player = player,
					.zone = zone,
					.column = std::nullopt,
					.index = static_cast<std::size_t>(found - cards.begin()),
			};
		}

		[[nodiscard]] auto decision_payload(const Duel& duel, const execution::Decision& decision) -> std::optional<PlayerDecisionView::Payload>
		{
			const state::Query query{duel.state()};

			return std::visit<std::optional<PlayerDecisionView::Payload>>(
				utility::Overloaded
				{
						[](const execution::TriggerOrderDecision&) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							// 事件载荷的可见范围需单独确定
							return std::nullopt;
						},
						[&](const execution::ChainResponseDecision& question) noexcept -> std::optional<PlayerDecisionView::Payload>
						{
							PlayerDecisionView::ChainResponseDecision result{.length = question.length, .speed = question.speed, .candidates = {}};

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

	auto DuelSession::progress() noexcept -> result_type<Status>
	{
		if (!action_->done())
		{
			id_.sequence += 1;
			return Status::WAITING;
		}

		auto result = action_->await_resume();
		action_.reset();

		if (!result)
		{
			return std::unexpected{std::move(result.error())};
		}

		return duel_.outcome() ? Status::FINISHED : Status::IDLE;
	}

	auto DuelSession::execute(const CatalogActionPayload action) noexcept -> execution::Task<result_type<>>
	{
		const auto to_instance = [this](const Handle handle) noexcept -> std::optional<state::reference_slot_type>
		{
			return duel_.handles().resolve(handle);
		};
		const auto to_instances = [&](const std::vector<Handle>& handles) noexcept -> std::optional<state::reference_slots_type>
		{
			state::reference_slots_type instances;
			instances.reserve(handles.size());

			for (const auto handle: handles)
			{
				const auto instance = to_instance(handle);
				if (!instance)
				{
					return std::nullopt;
				}
				instances.push_back(*instance);
			}
			return instances;
		};

		if (std::holds_alternative<AdvancePhaseAction>(action))
		{
			co_return co_await duel_.advance_phase_task();
		}

		if (const auto* summon = std::get_if<NormalSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			auto tributes = to_instances(summon->tributes);
			if (!card || !tributes)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown summon handle"}};
			}

			const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
			co_return co_await duel_.place_normal_summon(*card, summon->column, false, method, *tributes);
		}

		if (const auto* summon = std::get_if<SetSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			auto tributes = to_instances(summon->tributes);
			if (!card || !tributes)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown summon handle"}};
			}

			const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
			co_return co_await duel_.place_normal_summon(*card, summon->column, true, method, *tributes);
		}

		if (const auto* summon = std::get_if<FlipSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			if (!card)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown monster handle"}};
			}

			co_return co_await duel_.flip_summon_task(*card);
		}

		if (const auto* change = std::get_if<ChangePositionAction>(&action))
		{
			const auto card = to_instance(change->card);
			if (!card)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown monster handle"}};
			}

			co_return co_await duel_.change_position_task(*card, change->position);
		}

		if (const auto* attack = std::get_if<DeclareAttackAction>(&action))
		{
			const auto attacker = to_instance(attack->attacker);
			const auto target = attack->target ? to_instance(*attack->target) : std::nullopt;
			if (!attacker || (attack->target && !target))
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown attack handle"}};
			}

			co_return co_await duel_.resolve_attack(*attacker, target);
		}

		if (const auto* activate = std::get_if<ActivateAction>(&action))
		{
			const auto source = to_instance(activate->card);
			if (!source)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown activation handle"}};
			}

			co_return co_await duel_.activate_task(*source, activate->effect);
		}

		if (const auto* set = std::get_if<SetSpellTrapAction>(&action))
		{
			const auto card = to_instance(set->card);
			if (!card)
			{
				co_return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown spell/trap handle"}};
			}

			co_return co_await duel_.set_spell_trap_task(*card, set->placement);
		}

		std::unreachable();
	}

	DuelSession::DuelSession(const std::uint64_t session, content::CardSet cards, DuelConfig config)
		: id_{.session = session, .sequence = 0},
		  duel_{std::move(cards), execution::DecisionDriver{wait_}, std::move(config)} {}

	auto DuelSession::hash() const noexcept -> std::uint64_t
	{
		return duel_.hash();
	}

	auto DuelSession::snapshot() const noexcept -> std::optional<Snapshot>
	{
		if (action_ || !duel_.initialized())
		{
			return std::nullopt;
		}

		return duel_.snapshot();
	}

	auto DuelSession::restore(const Snapshot& snapshot) noexcept -> result_type<>
	{
		if (action_)
		{
			return busy();
		}

		auto result = duel_.restore(snapshot);
		if (result)
		{
			std::ignore = take_disclosures();
		}
		return result;
	}

	auto DuelSession::catalog() const -> result_type<std::vector<CatalogAction>>
	{
		if (action_)
		{
			return busy();
		}

		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		return duel_.catalog();
	}

	auto DuelSession::expand(const CatalogAction action) const -> result_type<std::vector<CatalogEntry>>
	{
		if (action_)
		{
			return busy();
		}

		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		return duel_.expand(action);
	}

	auto DuelSession::initialize() noexcept -> result_type<Status>
	{
		if (action_)
		{
			return busy();
		}

		if (duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::ALREADY_PERFORMED, .detail = "duel already initialized"}};
		}

		action_.emplace(duel_.initialize_task());
		action_->start();
		return progress();
	}

	auto DuelSession::start(CatalogActionPayload action) noexcept -> result_type<Status>
	{
		if (action_)
		{
			return busy();
		}
		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		action_.emplace(execute(std::move(action)));
		action_->start();
		return progress();
	}

	auto DuelSession::start(const DeclareAttackAction action) noexcept -> result_type<Status>
	{
		return start(CatalogActionPayload{action});
	}

	auto DuelSession::pending() const -> std::optional<DecisionRequest>
	{
		if (!wait_.question())
		{
			return std::nullopt;
		}

		const auto to_handle = [this](const state::reference_slot_type card) noexcept -> Handle
		{
			return duel_.handles().handle_of(card).value();
		};
		const auto to_handles = [&](const std::span<const state::reference_slot_type>& cards)noexcept -> std::vector<Handle>
		{
			return cards | std::views::transform(to_handle) | std::ranges::to<std::vector<Handle>>();
		};

		const auto player = respondent(*wait_.question());
		auto payload = std::visit<DecisionRequest::Payload>(
			utility::Overloaded
			{
					[&](const execution::TriggerOrderDecision& question) noexcept -> DecisionRequest::TriggerOrderDecision
					{
						auto candidates =
								question.candidates |
								std::views::transform(
									[&](const execution::TriggerChoice& candidate) noexcept -> DecisionRequest::TriggerOrderDecision::Choice
									{
										return
										{
												.source = to_handle(candidate.source.card),
												.index = candidate.source.index,
												.event = candidate.window.source,
												.chain_link = candidate.window.chain_link,
												.cards = to_handles(candidate.window.payload.cards),
												.player = candidate.window.payload.player,
												.amount = candidate.window.payload.amount,
										};
									}
								) |
								std::ranges::to<std::vector<DecisionRequest::TriggerOrderDecision::Choice>>();

						return {.candidates = std::move(candidates), .optional = question.optional};
					},
					[&](const execution::ChainResponseDecision& question) noexcept -> DecisionRequest::ChainResponseDecision
					{
						auto candidates =
								question.candidates |
								std::views::transform(
									[&](const execution::ChainResponseChoice& candidate) noexcept -> DecisionRequest::ChainResponseDecision::Choice
									{
										return
										{
												.source = to_handle(candidate.source),
												.effect = candidate.effect,
												.speed = candidate.speed,
										};
									}
								) |
								std::ranges::to<std::vector<DecisionRequest::ChainResponseDecision::Choice>>();

						return {.length = question.length, .speed = question.speed, .candidates = std::move(candidates)};
					},
					[&](const execution::AttackReplayDecision& question) noexcept -> DecisionRequest::AttackReplayDecision
					{
						auto candidates =
								question.candidates |
								std::views::transform(
									[&](const execution::AttackReplayChoice& candidate) noexcept -> DecisionRequest::AttackReplayDecision::Choice
									{
										return std::visit<DecisionRequest::AttackReplayDecision::Choice>(
											utility::Overloaded
											{
													[&](const execution::AttackMonster& attack) noexcept-> Handle
													{
														return to_handle(attack.target);
													},
													[](const auto& other) noexcept -> auto
													{
														return other;
													}
											},
											candidate
										);
									}
								) |
								std::ranges::to<std::vector<DecisionRequest::AttackReplayDecision::Choice>>();

						return {.attacker = to_handle(question.attacker), .candidates = std::move(candidates)};
					},
					[&](const execution::CardSelectionDecision& question) noexcept -> DecisionRequest::CardSelectionDecision
					{
						return {.min = question.min, .max = question.max, .candidates = to_handles(question.candidates)};
					},

					[&](const execution::MonsterLocationDecision& question) noexcept -> DecisionRequest::MonsterLocationDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
					[&](const execution::MonsterPositionDecision& question) noexcept -> DecisionRequest::MonsterPositionDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
			},
			*wait_.question()
		);

		return DecisionRequest{.id = id_, .player = player, .payload = std::move(payload)};
	}

	auto DuelSession::pending_view(const PlayerViewBuilder& builder) const -> result_type<std::optional<PlayerDecisionView>>
	{
		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		const auto& question = wait_.question();
		if (!question || respondent(*question) != builder.viewer())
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

	auto DuelSession::take_disclosures() noexcept -> execution::DisclosureList
	{
		return duel_.executor_.take_disclosures();
	}

	auto DuelSession::player_view(PlayerViewBuilder& builder, const std::span<const execution::Disclosure> disclosures) const noexcept -> result_type<PlayerView>
	{
		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		return builder.build(duel_, disclosures);
	}

	auto DuelSession::reply(const domain::Player player, const DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>
	{
		if (id != id_ || !wait_.resume(player, std::move(indices)))
		{
			return invalid_reply();
		}

		return progress();
	}

	auto DuelSession::reply_view(const domain::Player player, const DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>
	{
		const auto& question = wait_.question();
		if (id != id_ || !question || respondent(*question) != player)
		{
			return invalid_reply();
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
					return invalid_reply();
				}

				index = (*ordered)[index].index;
			}
		}
		else if (!decision_payload(duel_, *question))
		{
			return unsupported_view();
		}

		return reply(player, id, std::move(indices));
	}
}
