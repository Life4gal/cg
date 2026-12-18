#include <cg/service/match_driver.hpp>

#include <cg/flow/match_record.hpp>

namespace cg::service
{
	auto MatchDriver::player_update(
		flow::PlayerViewBuilder& builder,
		const flow::DuelSession::Status status,
		const std::span<const execution::Disclosure> disclosures
	) const noexcept -> PlayerUpdate
	{
		auto view = session_.player_view(builder, disclosures).value();
		auto pending = session_.pending_view(builder).transform_error(
			[](const flow::Rejection& error) noexcept -> domain::RejectReason
			{
				return error.reason;
			}
		);

		return {.status = status, .view = std::move(view), .pending = std::move(pending)};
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
				.first = player_update(first_, result->status, disclosures),
				.second = player_update(second_, result->status, disclosures),
				.execution_error = std::move(result->execution_error),
		};
	}

	MatchDriver::MatchDriver(const std::uint64_t session, content::CardSet cards, flow::DuelConfig config) noexcept
		: session_{session, std::move(cards), std::move(config)},
		  first_{domain::Player::FIRST},
		  second_{domain::Player::SECOND} {}

	MatchDriver::MatchDriver(const std::uint64_t session, const content::CardSet& cards, const flow::DuelConfig& config, flow::MatchRecord& record) noexcept
		: session_{session, cards, config, record},
		  first_{domain::Player::FIRST},
		  second_{domain::Player::SECOND} {}

	auto MatchDriver::initialize() noexcept -> flow::result_type<MatchUpdate>
	{
		return update(session_.initialize());
	}

	auto MatchDriver::expand(const domain::Player player, const flow::CatalogAction action) const noexcept -> flow::result_type<std::optional<flow::PlayerActionView>>
	{
		if (player != domain::Player::FIRST && player != domain::Player::SECOND)
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}

		return session_.expand_view(player == domain::Player::FIRST ? first_ : second_, action);
	}

	auto MatchDriver::start(const domain::Player player, const flow::CatalogId& id, const std::size_t index) noexcept -> flow::result_type<MatchUpdate>
	{
		return update(session_.start_view(player, id, index));
	}

	auto MatchDriver::reply(const domain::Player player, const flow::DecisionId& id, std::vector<std::size_t> indices) noexcept -> flow::result_type<MatchUpdate>
	{
		return update(session_.reply_view(player, id, std::move(indices)));
	}

	auto MatchDriver::reconnect(const domain::Player player) noexcept -> flow::result_type<PlayerUpdate>
	{
		if (player != domain::Player::FIRST && player != domain::Player::SECOND)
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid player");
		}

		const auto status = session_.current_status();
		if (!status)
		{
			return flow::fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		return player_update(player == domain::Player::FIRST ? first_ : second_, *status, {});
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

		first_.reset();
		second_.reset();

		return update(flow::DuelSession::Progress{.status = session_.current_status().value(), .execution_error = std::nullopt});
	}
}
