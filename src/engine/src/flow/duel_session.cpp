#include <cg/flow/duel_session.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/execution/normal_summon.hpp>
#include <cg/flow/detail/session.hpp>
#include <cg/flow/match_record.hpp>
#include <cg/flow/special_summon_procedure.hpp>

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

	auto DuelSession::prepare_summon(const NormalSummonAction& summon) noexcept -> result_type<action_task_type>
	{
		const auto& handles = duel_.handles();
		const auto monster = handles.resolve(summon.card);

		if (summon.type != domain::NormalSummonType::SUMMON && summon.type != domain::NormalSummonType::SET)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid normal summon type");
		}

		if (!monster)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unknown summon handle");
		}

		if (summon.tributes.size() > execution::NormalSummonTribute::max_count)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "too many tributes");
		}

		state::reference_slots_type materials{};
		materials.reserve(summon.tributes.size());
		for (const auto handle: summon.tributes)
		{
			const auto tribute = handles.resolve(handle);
			if (!tribute)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown tribute handle");
			}

			materials.push_back(*tribute);
		}

		// 权威记录使用规范顺序:己方在前,每方按主怪兽区、额外怪兽区及列排列
		if (const auto position = [player = duel_.turn().turn_player()](const state::reference_slot_type tribute) noexcept -> execution::NormalSummonTribute
			{
				return execution::normal_summon_tribute(player, tribute);
			};
			!std::ranges::is_sorted(materials, {}, position))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute order");
		}

		if (auto check = duel_.normal_summon_checks(*monster, summon.column, materials);
			!check)
		{
			return std::unexpected{std::move(check.error())};
		}

		return duel_.place_normal_summon(*monster, summon.column, summon.type, std::move(materials));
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

		if (const auto* summon = std::get_if<NormalSummonAction>(&action))
		{
			return prepare_summon(*summon);
		}

		if (auto* summon = std::get_if<SpecialSummonAction>(&action))
		{
			auto procedure = duel_.prepare_special_summon(*summon);
			if (!procedure)
			{
				return std::unexpected{std::move(procedure.error())};
			}

			if (auto* selection = std::get_if<SpecialSummonAction::synchro_materials_type>(&summon->parameters))
			{
				const auto& materials = std::get<state::reference_slots_type>(procedure->preparation);
				for (std::size_t i = 1; i < materials.size(); ++i)
				{
					selection->non_tuners[i - 1] = *handles.handle_of(materials[i]);
				}
			}

			return duel_.place_special_summon(*std::move(procedure));
		}

		if (const auto* summon = std::get_if<FlipSummonAction>(&action))
		{
			const auto card = handles.resolve(summon->card);
			if (!card)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown monster handle");
			}

			if (auto check = duel_.can_flip_summon(*card);
				!check)
			{
				return std::unexpected{std::move(check.error())};
			}

			return duel_.flip_summon_task(*card);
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
