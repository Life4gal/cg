#include <cg/flow/match_driver.hpp>

#include <cg/flow/match_record.hpp>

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
		  second_{domain::Player::SECOND},
		  record_{nullptr} {}

	MatchDriver::MatchDriver(const std::uint64_t session, const content::CardSet& cards, const DuelConfig& config, MatchRecord& record) noexcept
		: MatchDriver{session, cards, config}
	{
		record = MatchRecord{.fingerprint = cards.fingerprint(), .config = config, .steps = {}};
		record_ = &record;
	}

	auto MatchDriver::initialize() noexcept -> result_type<MatchUpdate>
	{
		const auto previous = session_.current_status();
		auto result = session_.initialize();

		if (!result && (previous || !session_.current_status()))
		{
			return std::unexpected{std::move(result.error())};
		}

		if (record_)
		{
			record_->steps.push_back({.input = MatchRecord::Initialize{}, .check = MatchRecord::capture(session_, result)});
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
		auto action = session_.resolve_action(player, id, index);
		if (!action)
		{
			return std::unexpected{std::move(action.error())};
		}

		if (!record_)
		{
			return update(session_.start(*std::move(action)));
		}

		auto result = session_.start(*action);
		record_->steps.push_back({.input = *std::move(action), .check = MatchRecord::capture(session_, result)});

		return update(std::move(result));
	}

	auto MatchDriver::reply(const domain::Player player, const DecisionId& id, std::vector<std::size_t> indices) noexcept -> result_type<MatchUpdate>
	{
		auto mapped = session_.resolve_reply(player, id, indices);
		if (!mapped)
		{
			return std::unexpected{std::move(mapped.error())};
		}

		result_type<DuelSession::Status> result;
		if (record_)
		{
			result = session_.reply(player, id, indices);
		}
		else
		{
			result = session_.reply(player, id, std::move(indices));
		}

		// 答复校验失败时原问题仍在等待
		// 恢复后执行出错时根任务已结束
		if (!result && session_.current_status() == DuelSession::Status::WAITING)
		{
			return std::unexpected{std::move(result.error())};
		}

		if (record_)
		{
			record_->steps.push_back(
				{
						.input = MatchRecord::Reply{.player = player, .decision = *mapped, .indices = std::move(indices)},  // NOLINT(bugprone-use-after-move)
						.check = MatchRecord::capture(session_, result)
				}
			);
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
		const auto status = session_.current_status().value();
		if (record_)
		{
			record_->steps.push_back({.input = std::make_shared<const Snapshot>(snapshot), .check = MatchRecord::capture(session_, status)});
		}

		return update(status);
	}
}
