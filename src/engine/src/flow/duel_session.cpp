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

	auto DuelSession::execute(const CatalogActionPayload action) noexcept -> execution::Task<result_type<>>
	{
		const auto to_instance = [this](const Handle handle) noexcept -> std::optional<state::reference_slot_type>
		{
			return duel_.handles().resolve(handle);
		};
		const auto to_instances = [&](const handles_type& handles) noexcept -> std::optional<state::reference_slots_type>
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

		if (const auto* advance = std::get_if<AdvancePhaseAction>(&action))
		{
			co_return co_await duel_.advance_phase_task(advance->destination);
		}

		if (const auto* summon = std::get_if<NormalSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			auto tributes = to_instances(summon->tributes);
			if (!card || !tributes)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown summon handle");
			}

			const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
			co_return co_await duel_.place_normal_summon(*card, summon->column, domain::NormalSummonType::SUMMON, method, *tributes);
		}

		if (const auto* summon = std::get_if<SetSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			auto tributes = to_instances(summon->tributes);
			if (!card || !tributes)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown summon handle");
			}

			const auto method = tributes->empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE;
			co_return co_await duel_.place_normal_summon(*card, summon->column, domain::NormalSummonType::SET, method, *tributes);
		}

		if (const auto* summon = std::get_if<FlipSummonAction>(&action))
		{
			const auto card = to_instance(summon->card);
			if (!card)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown monster handle");
			}

			co_return co_await duel_.flip_summon_task(*card);
		}

		if (const auto* change = std::get_if<ChangePositionAction>(&action))
		{
			const auto card = to_instance(change->card);
			if (!card)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown monster handle");
			}

			co_return co_await duel_.change_position_task(*card, change->position);
		}

		if (const auto* attack = std::get_if<DeclareAttackAction>(&action))
		{
			const auto attacker = to_instance(attack->attacker);
			const auto target = attack->target ? to_instance(*attack->target) : std::nullopt;
			if (!attacker || (attack->target && !target))
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown attack handle");
			}

			co_return co_await duel_.resolve_attack(*attacker, target);
		}

		if (const auto* activate = std::get_if<ActivateAction>(&action))
		{
			const auto source = to_instance(activate->card);
			if (!source)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown activation handle");
			}

			co_return co_await duel_.activate_task(*source, activate->effect);
		}

		if (const auto* set = std::get_if<SetSpellTrapAction>(&action))
		{
			const auto card = to_instance(set->card);
			if (!card)
			{
				co_return fail(domain::RejectReason::INVALID_TARGET, "unknown spell/trap handle");
			}

			co_return co_await duel_.set_spell_trap_task(*card, set->placement);
		}

		std::unreachable();
	}

	auto DuelSession::start_resolved(CatalogActionPayload action) noexcept -> Progress
	{
		// 进入规则执行即结束这一轮空闲期,包括挂起或结算中途失败的动作
		catalog_revision_ += 1;
		action_.emplace(execute(record_ ? action : std::move(action)));
		action_->start();

		auto result = progress();
		if (record_)
		{
			record_->steps.push_back(
				{
						.input = std::move(action), // NOLINT(bugprone-use-after-move)
						.check = MatchRecord::capture(*this, result)
				}
			);
		}

		return result;
	}

	DuelSession::DuelSession(const session_type session, content::CardSet cards, DuelConfig config) noexcept
		: id_{.session = session, .sequence = 0},
		  catalog_revision_{0},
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
			catalog_revision_ += 1;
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

	auto DuelSession::catalog() const noexcept -> result_type<std::vector<CatalogAction>>
	{
		if (action_)
		{
			return detail::busy();
		}

		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return duel_.catalog();
	}

	auto DuelSession::expand(const CatalogAction action) const noexcept -> result_type<CatalogEntries>
	{
		if (action_)
		{
			return detail::busy();
		}

		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return duel_.expand(action);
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

	auto DuelSession::start(CatalogActionPayload action) noexcept -> progress_result_type
	{
		if (action_)
		{
			return detail::busy();
		}
		if (!duel_.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		// 无参数的推进沿用原阶段顺序,记录时保存实际申请的目的地
		if (auto* advance = std::get_if<AdvancePhaseAction>(&action);
			advance && !advance->destination)
		{
			advance->destination = duel_.turn().next_phase();
		}

		// 权威提交与重放共用完整候选校验。玩家入口已在映射时选出合法候选
		const auto entries = duel_.expand(catalog_action_of(action));
		const auto entry = std::ranges::find(entries, action, &CatalogEntry::action);
		if (entry == entries.end())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unknown catalog action");
		}
		if (!entry->available)
		{
			return fail(entry->reason.value_or(domain::RejectReason::INVALID_TARGET), "unavailable catalog action");
		}

		return start_resolved(std::move(action));
	}

	auto DuelSession::start(const DeclareAttackAction action) noexcept -> progress_result_type
	{
		return start(CatalogActionPayload{action});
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
									[&](const execution::AttackReplayChoice& candidate) noexcept -> DecisionRequest::AttackReplayDecision::Choice
									{
										return std::visit<DecisionRequest::AttackReplayDecision::Choice>(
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
