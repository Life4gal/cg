#include <cg/service/match_driver.hpp>

#include <span>

#include <cg/flow/match_record.hpp>

namespace cg::service
{
	namespace
	{
		[[nodiscard]] auto make_player_update(
			flow::PlayerSession& player,
			const flow::SessionStatus status,
			const std::span<const execution::Disclosure> disclosures
		) noexcept -> PlayerUpdate
		{
			auto view = player.view(disclosures).value();
			auto pending = player.pending().transform_error(
				[](const flow::Rejection& error) noexcept -> domain::RejectReason
				{
					return error.reason;
				}
			);

			return
			{
					.status = status,
					.view = std::move(view),
					.pending = std::move(pending),
					.actions = player.action_context(),
			};
		}
	}

	auto MatchDriver::update(flow::DuelSession::progress_result_type result) noexcept -> flow::result_type<MatchUpdate>
	{
		if (!result)
		{
			return std::unexpected{std::move(result.error())};
		}

		const auto disclosures = session_.take_disclosures();

		return MatchUpdate
		{
				.first = make_player_update(players_[0], result->status, disclosures),
				.second = make_player_update(players_[1], result->status, disclosures),
				.execution_error = std::move(result->execution_error),
		};
	}

	MatchDriver::MatchDriver(const session_type session, content::CardSet cards, flow::DuelConfig config) noexcept
		: session_{session, std::move(cards), std::move(config)},
		  players_{flow::PlayerSession{session_, domain::Player::FIRST}, flow::PlayerSession{session_, domain::Player::SECOND}} {}

	MatchDriver::MatchDriver(const session_type session, const content::CardSet& cards, const flow::DuelConfig& config, flow::MatchRecord& record) noexcept
		: session_{session, cards, config, record},
		  players_{flow::PlayerSession{session_, domain::Player::FIRST}, flow::PlayerSession{session_, domain::Player::SECOND}} {}

	auto MatchDriver::initialize() noexcept -> flow::result_type<MatchUpdate>
	{
		return update(session_.initialize());
	}

	auto MatchDriver::expand(const domain::Player player, const flow::CatalogAction action) const noexcept -> flow::result_type<std::optional<flow::PlayerActionView>>
	{
		if (std::to_underlying(player) >= players_.size())
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}

		return players_[std::to_underlying(player)].expand(action);
	}

	auto MatchDriver::start(const domain::Player player, const flow::CatalogId& id, const flow::PlayerActionInput& input) noexcept -> flow::result_type<MatchUpdate>
	{
		if (std::to_underlying(player) >= players_.size())
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}
		return update(players_[std::to_underlying(player)].start(id, input));
	}

	auto MatchDriver::reply(const domain::Player player, const flow::DecisionId& id, indices_type indices) noexcept -> flow::result_type<MatchUpdate>
	{
		if (std::to_underlying(player) >= players_.size())
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}
		return update(players_[std::to_underlying(player)].reply(id, std::move(indices)));
	}

	auto MatchDriver::reconnect(const domain::Player player) noexcept -> flow::result_type<PlayerUpdate>
	{
		if (std::to_underlying(player) >= players_.size())
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}

		const auto status = session_.current_status();
		if (!status)
		{
			return flow::fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return make_player_update(players_[std::to_underlying(player)], *status, {});
	}

	auto MatchDriver::hash() const noexcept -> std::uint64_t
	{
		return session_.hash();
	}

	auto MatchDriver::snapshot() const noexcept -> std::optional<flow::Snapshot>
	{
		return session_.snapshot();
	}

	auto MatchDriver::restore(const flow::Snapshot& snapshot) noexcept -> flow::result_type<MatchUpdate>
	{
		if (auto result = session_.restore(snapshot); !result)
		{
			return std::unexpected{std::move(result.error())};
		}

		for (auto& player: players_)
		{
			player.reset();
		}

		return update(flow::DuelSession::Progress{.status = session_.current_status().value(), .execution_error = std::nullopt});
	}
}
