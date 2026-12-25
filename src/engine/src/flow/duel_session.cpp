#include <cg/flow/duel_session.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/flow/detail/session.hpp>
#include <cg/flow/match_record.hpp>

namespace cg::flow
{
	auto DuelSession::progress() noexcept -> Progress
	{
		if (!action_->done())
		{
			id_.sequence += 1;

			return {.status = SessionStatus::WAITING, .execution_error = std::nullopt};
		}

		auto result = action_->await_resume();
		action_.reset();

		return
		{
				.status = duel_.outcome() ? SessionStatus::FINISHED : SessionStatus::IDLE,
				.execution_error = result ? std::nullopt : std::optional{std::move(result.error())},
		};
	}

	auto DuelSession::prepare(DuelAction& action) noexcept -> result_type<action_task_type>
	{
		const auto& handles = duel_.handles();

		if (const auto* advance = std::get_if<AdvancePhaseAction>(&action))
		{
			if (!advance->destination && duel_.turn().phase() != domain::Phase::END)
			{
				return fail(domain::RejectReason::WRONG_PHASE, "end turn requires end phase");
			}

			if (auto check = duel_.can_advance_phase(advance->destination);
				!check)
			{
				return std::unexpected{std::move(check.error())};
			}

			return duel_.advance_phase_task(advance->destination);
		}

		const auto start_summon = [this](auto& summon) noexcept -> result_type<action_task_type>
		{
			auto plan = duel_.prepare_summon(summon);
			if (!plan.has_value())
			{
				return std::unexpected{std::move(plan.error())};
			}

			return duel_.start_summon(*std::move(plan));
		};
		if (auto* summon = std::get_if<NormalSummonAction>(&action))
		{
			return start_summon(*summon);
		}
		if (auto* summon = std::get_if<SpecialSummonAction>(&action))
		{
			return start_summon(*summon);
		}
		if (auto* summon = std::get_if<FlipSummonAction>(&action))
		{
			return start_summon(*summon);
		}

		if (const auto* change = std::get_if<ChangePositionAction>(&action))
		{
			const auto card = handles.resolve(change->card);
			if (!card)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown monster handle");
			}

			if (auto check = duel_.can_change_position(*card, change->position);
				!check)
			{
				return std::unexpected{std::move(check.error())};
			}

			return duel_.change_position_task(*card, change->position);
		}

		if (const auto* attack = std::get_if<DeclareAttackAction>(&action))
		{
			const auto attacker = handles.resolve(attack->attacker);
			const auto target = attack->target ? handles.resolve(*attack->target) : std::nullopt;
			if (!attacker || (attack->target && !target))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown attack handle");
			}

			if (auto check = target ? duel_.can_declare_attack(*attacker, *target) : duel_.can_declare_direct_attack(*attacker);
				!check)
			{
				return std::unexpected{std::move(check.error())};
			}

			return duel_.resolve_attack(*attacker, target);
		}

		if (const auto* activate = std::get_if<ActivateAction>(&action))
		{
			const auto source = handles.resolve(activate->card);
			if (!source)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown activation handle");
			}

			auto activation = duel_.prepare_activation(*source, activate->effect);
			if (!activation)
			{
				return std::unexpected{std::move(activation.error())};
			}

			return duel_.activate_task(*std::move(activation));
		}

		if (const auto* set = std::get_if<SetSpellTrapAction>(&action))
		{
			const auto card = handles.resolve(set->card);
			if (!card)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown spell/trap handle");
			}

			if (auto check = duel_.can_set_spell_trap(*card, set->placement);
				!check)
			{
				return std::unexpected{std::move(check.error())};
			}

			return duel_.set_spell_trap_task(*card, set->placement);
		}

		std::unreachable();
	}

	DuelSession::DuelSession(const session_type session, content::CardSet cards, DuelConfig config) noexcept
		: id_{.session = session, .sequence = 0},
		  action_revision_{0},
		  duel_{std::move(cards), execution::DecisionDriver{wait_}, std::move(config)},
		  record_{nullptr} {}

	DuelSession::DuelSession(const session_type session, const content::CardSet& cards, const DuelConfig& config, MatchRecord& record) noexcept
		: DuelSession{session, cards, config}
	{
		record = MatchRecord{.fingerprint = cards.fingerprint(), .config = config, .steps = {}};
		record_ = &record;
	}

	auto DuelSession::current_status() const noexcept -> std::optional<SessionStatus>
	{
		if (!duel_.initialized())
		{
			return std::nullopt;
		}

		if (action_)
		{
			return SessionStatus::WAITING;
		}

		return duel_.outcome() ? SessionStatus::FINISHED : SessionStatus::IDLE;
	}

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
			return detail::busy();
		}

		auto result = duel_.restore(snapshot);
		if (result)
		{
			action_revision_ += 1;
			std::ignore = take_disclosures();

			if (record_)
			{
				record_->steps.push_back(
					{
							.input = std::make_shared<const Snapshot>(snapshot),
							.check = MatchRecord::capture(*this, {.status = current_status().value(), .execution_error = std::nullopt}),
					}
				);
			}
		}

		return result;
	}

	auto DuelSession::initialize() noexcept -> progress_result_type
	{
		if (action_)
		{
			return detail::busy();
		}

		if (duel_.initialized())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "duel already initialized");
		}

		action_.emplace(duel_.initialize_task());
		action_->start();

		auto result = progress();
		if (record_)
		{
			record_->steps.push_back({.input = MatchRecord::Initialize{}, .check = MatchRecord::capture(*this, result)});
		}

		return result;
	}

	auto DuelSession::start(DuelAction action) noexcept -> progress_result_type
	{
		if (action_)
		{
			return detail::busy();
		}
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		// 入口拒绝时保留本轮操作权,只有完整通过校验才启动任务并写记录。
		auto task = prepare(action);
		if (!task)
		{
			return std::unexpected{std::move(task.error())};
		}

		action_revision_ += 1;
		action_.emplace(*std::move(task));
		action_->start();
		auto result = progress();
		if (record_)
		{
			record_->steps.push_back({.input = std::move(action), .check = MatchRecord::capture(*this, result)});
		}

		return result;
	}

	auto DuelSession::pending() const noexcept -> std::optional<DecisionRequest>
	{
		if (!wait_.question())
		{
			return std::nullopt;
		}

		const auto to_handle = [this](const state::reference_slot_type card) noexcept -> Handle
		{
			return duel_.handles().handle_of(card).value();
		};

		const auto to_handles = [&](const std::span<const state::reference_slot_type> cards) noexcept -> flow::handles_type
		{
			return cards | std::views::transform(to_handle) | std::ranges::to<flow::handles_type>();
		};

		const auto player = wait_.question()->player();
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
								std::ranges::to<DecisionRequest::TriggerOrderDecision::candidates_type>();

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
								std::ranges::to<DecisionRequest::ChainResponseDecision::candidates_type>();

						return {.length = question.length, .speed = question.speed, .candidates = std::move(candidates)};
					},
					[&](const execution::AttackReplayDecision& question) noexcept -> DecisionRequest::AttackReplayDecision
					{
						auto candidates =
								question.candidates |
								std::views::transform(
									[&](const execution::AttackReplayDecision::choice_type& candidate) noexcept -> DecisionRequest::AttackReplayDecision::choice_type
									{
										return std::visit<DecisionRequest::AttackReplayDecision::choice_type>(
											utility::Overloaded
											{
													[&](const execution::AttackMonster& attack) noexcept -> Handle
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
								std::ranges::to<DecisionRequest::AttackReplayDecision::candidates_type>();

						return {.attacker = to_handle(question.attacker), .candidates = std::move(candidates)};
					},
					[&](const execution::CardSelectionDecision& question) noexcept -> DecisionRequest::CardSelectionDecision
					{
						return {.min = question.min, .max = question.max, .candidates = to_handles(question.candidates)};
					},
					[&](const execution::OverlaySelectionDecision& question) noexcept -> DecisionRequest::OverlaySelectionDecision
					{
						return {.host = to_handle(question.host), .candidates = to_handles(question.candidates)};
					},
					[&](const execution::MonsterLocationDecision& question) noexcept -> DecisionRequest::MonsterLocationDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
					[&](const execution::SpellTrapLocationDecision& question) noexcept -> DecisionRequest::SpellTrapLocationDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
					[&](const execution::MonsterPositionDecision& question) noexcept -> DecisionRequest::MonsterPositionDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
					[&](const execution::SynchroMaterialDecision& question) noexcept -> DecisionRequest::SynchroMaterialDecision
					{
						return {.card = to_handle(question.card), .selection = question.selection.get()};
					},
					[&](const execution::LinkMaterialDecision& question) noexcept -> DecisionRequest::LinkMaterialDecision
					{
						return {.card = to_handle(question.card), .selection = question.selection.get()};
					},
					[&](const execution::XyzProcedureDecision& question) noexcept -> DecisionRequest::XyzProcedureDecision
					{
						return {.card = to_handle(question.card), .candidates = {question.candidates.begin(), question.candidates.end()}};
					},
					[&](const execution::XyzMaterialDecision& question) noexcept -> DecisionRequest::XyzMaterialDecision
					{
						return {.card = to_handle(question.card), .route = question.route, .selection = question.selection.get()};
					},
			},
			*wait_.question()
		);

		return DecisionRequest{.id = id_, .player = player, .payload = std::move(payload)};
	}

	auto DuelSession::take_disclosures() noexcept -> execution::DisclosureList
	{
		return duel_.executor_.take_disclosures();
	}

	auto DuelSession::reply(const domain::Player player, const DecisionId id, indices_type indices) noexcept -> progress_result_type
	{
		if (id != id_ || !wait_.question())
		{
			return detail::invalid_reply();
		}

		// 恢复协程会释放当前问题,并可能立即进入下一次等待
		const auto decision = wait_.question()->kind();
		if (!wait_.resume(player, record_ ? indices : std::move(indices)))
		{
			return detail::invalid_reply();
		}

		auto result = progress();
		if (record_)
		{
			record_->steps.push_back(
				{
						.input = MatchRecord::Reply{.player = player, .decision = decision, .indices = std::move(indices)}, // NOLINT(bugprone-use-after-move)
						.check = MatchRecord::capture(*this, result),
				}
			);
		}
		return result;
	}
}
