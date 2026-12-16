#include <cg/flow/duel_session.hpp>

#include <algorithm>

#include <cg/utility/functional.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] constexpr auto busy() noexcept -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::ALREADY_PERFORMED, .detail = "an action is waiting for a decision"}};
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

		return duel_.restore(snapshot);
	}

	auto DuelSession::start(const DeclareAttackAction action) noexcept -> result_type<Status>
	{
		if (action_)
		{
			return busy();
		}
		if (!duel_.initialized())
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}
		const auto attacker = duel_.handles().resolve(action.attacker);
		const auto target = action.target ? duel_.handles().resolve(*action.target) : std::nullopt;
		if (!attacker || (action.target && !target))
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "unknown attack handle"}};
		}

		action_.emplace(duel_.resolve_attack(*attacker, target));
		action_->start();
		return progress();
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

		const auto player = std::visit(
			[](const auto& question) noexcept -> domain::Player
			{
				return question.player;
			},
			*wait_.question()
		);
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

						return {.candidates = std::move(candidates), .attacker = to_handle(question.attacker)};
					},
					[&](const execution::CardSelectionDecision& question) noexcept -> DecisionRequest::CardSelectionDecision
					{
						return {.candidates = to_handles(question.candidates), .min = question.min, .max = question.max};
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

	auto DuelSession::reply(const domain::Player player, const DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>
	{
		if (id != id_ || !wait_.resume(player, std::move(indices)))
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "invalid decision reply"}};
		}

		return progress();
	}
}
