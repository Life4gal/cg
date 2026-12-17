#include <cg/flow/match_driver.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] auto invalid_player() -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::INVALID_TARGET, .detail = "invalid player"}};
		}
	}

	auto MatchDriver::player_update(
		PlayerViewBuilder& builder,
		const DuelSession::Status status,
		const std::span<const execution::Disclosure> disclosures
	) const noexcept -> PlayerUpdate
	{
		auto view = session_.player_view(builder, disclosures).value();
		auto pending = session_.pending_view(builder).transform_error(
			[](const Rejection& error) noexcept -> domain::RejectReason
			{
				return error.reason;
			}
		);

		return {.status = status, .view = std::move(view), .pending = std::move(pending)};
	}

	auto MatchDriver::update(result_type<DuelSession::Status> result) noexcept -> result_type<MatchUpdate>
	{
		const auto status = result ? *result : session_.current_status().value();
		const auto disclosures = session_.take_disclosures();

		return MatchUpdate
		{
				.first = player_update(first_, status, disclosures),
				.second = player_update(second_, status, disclosures),
				.execution_error = result ? std::nullopt : std::optional{std::move(result.error())},
		};
	}

	MatchDriver::MatchDriver(const std::uint64_t session, content::CardSet cards, DuelConfig config) noexcept
		: session_{session, std::move(cards), std::move(config)},
		  first_{domain::Player::FIRST},
		  second_{domain::Player::SECOND} {}

	auto MatchDriver::initialize() noexcept -> result_type<MatchUpdate>
	{
		const auto previous = session_.current_status();
		auto result = session_.initialize();

		if (!result && (previous || !session_.current_status()))
		{
			return std::unexpected{std::move(result.error())};
		}

		return update(std::move(result));
	}

	auto MatchDriver::expand(const domain::Player player, const CatalogAction action) const noexcept -> result_type<std::optional<PlayerActionView>>
	{
		if (player != domain::Player::FIRST && player != domain::Player::SECOND)
		{
			return invalid_player();
		}

		return session_.expand_view(player == domain::Player::FIRST ? first_ : second_, action);
	}

	auto MatchDriver::start(const domain::Player player, const CatalogId& id, const std::size_t index) noexcept -> result_type<MatchUpdate>
	{
		const auto revision = session_.catalog_revision_;
		auto result = session_.start_view(player, id, index);

		// 进入执行后目录轮次必然变化,即使结算中途失败
		if (!result && revision == session_.catalog_revision_)
		{
			return std::unexpected{std::move(result.error())};
		}

		return update(std::move(result));
	}

	auto MatchDriver::reply(const domain::Player player, const DecisionId& id, std::vector<std::size_t> indices) noexcept -> result_type<MatchUpdate>
	{
		const auto waiting = session_.current_status() == DuelSession::Status::WAITING;
		auto result = session_.reply_view(player, id, std::move(indices));

		// 答复校验失败时原问题仍在等待
		// 恢复后执行出错时根任务已结束
		if (!result && (!waiting || session_.current_status() == DuelSession::Status::WAITING))
		{
			return std::unexpected{std::move(result.error())};
		}

		return update(std::move(result));
	}

	auto MatchDriver::reconnect(const domain::Player player) noexcept -> result_type<PlayerUpdate>
	{
		if (player != domain::Player::FIRST && player != domain::Player::SECOND)
		{
			return invalid_player();
		}

		const auto status = session_.current_status();
		if (!status)
		{
			return std::unexpected{Rejection{.reason = domain::RejectReason::NOT_INITIALIZED, .detail = "duel not initialized"}};
		}

		return player_update(player == domain::Player::FIRST ? first_ : second_, *status, {});
	}

	auto MatchDriver::hash() const noexcept -> std::uint64_t
	{
		return session_.hash();
	}

	auto MatchDriver::snapshot() const noexcept -> std::optional<Snapshot>
	{
		return session_.snapshot();
	}

	auto MatchDriver::restore(const Snapshot& snapshot) noexcept -> result_type<MatchUpdate>
	{
		if (auto result = session_.restore(snapshot); !result)
		{
			return std::unexpected{std::move(result.error())};
		}

		first_.reset();
		second_.reset();
		return update(session_.current_status().value());
	}
}
