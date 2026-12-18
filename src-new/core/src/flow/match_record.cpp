#include <cg/flow/match_record.hpp>

#include <algorithm>
#include <sstream>

#include <cg/utility/hash.hpp>
#include <cg/state/query.hpp>

namespace cg::flow
{
	namespace
	{
		[[nodiscard]] auto compare(const MatchRecord::Check& expected, const MatchRecord::Check& actual, const bool checkpoint = false) noexcept -> std::optional<MatchReplay::Mismatch>
		{
			if (expected.status != actual.status)
			{
				return MatchReplay::Mismatch::STATUS;
			}
			// 检查点只恢复该步结束时的局面,执行错误属于此前的输入
			if (!checkpoint && expected.error != actual.error)
			{
				return MatchReplay::Mismatch::EXECUTION_ERROR;
			}
			if (expected.hash != actual.hash)
			{
				return MatchReplay::Mismatch::STATE;
			}
			if (expected.random_hash != actual.random_hash)
			{
				return MatchReplay::Mismatch::RANDOM;
			}
			if (expected.order_hash != actual.order_hash)
			{
				return MatchReplay::Mismatch::ORDER;
			}
			return std::nullopt;
		}
	}

	auto DuelSession::random_hash() const noexcept -> std::uint64_t
	{
		std::ostringstream stream{};
		stream << duel_.random_;
		return utility::fnv1a_64(stream.view());
	}


	auto DuelSession::order_hash() const noexcept -> std::uint64_t
	{
		const state::Query query{duel_.state()};

		std::uint64_t result = 14695981039346656037ull;
		const auto mix = [&](const std::uint64_t value) noexcept -> void
		{
			result = (result ^ value) * 1099511628211ull;
		};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto zone: domain::zones)
			{
				const auto cards = query.collect_zone_card(player, zone);
				mix(cards.size());
				for (const auto card: cards)
				{
					mix(duel_.handles().handle_of(card).value().raw());
				}
			}
		}

		return result;
	}

	auto MatchRecord::capture(const DuelSession& session, const result_type<DuelSession::Status>& result) noexcept -> Check
	{
		return
		{
				.status = session.current_status().value(),
				.error = result ? std::nullopt : std::optional{result.error().reason},
				.hash = session.hash(),
				.random_hash = session.random_hash(),
				.order_hash = session.order_hash(),
		};
	}

	auto MatchReplay::run(
		const std::uint64_t session,
		content::CardSet cards,
		const MatchRecord& record,
		const Checkpoint* checkpoint
	) noexcept -> std::expected<std::unique_ptr<DuelSession>, Failure>
	{
		if (record.version != MatchRecord::current_version)
		{
			return std::unexpected{Failure{.reason = Mismatch::VERSION, .step = std::nullopt}};
		}
		if (record.fingerprint != cards.fingerprint())
		{
			return std::unexpected{Failure{.reason = Mismatch::CARD_SET, .step = std::nullopt}};
		}

		auto replay = std::make_unique<DuelSession>(session, std::move(cards), record.config);
		std::size_t begin = 0;
		if (checkpoint)
		{
			const auto index = checkpoint->step;
			if (index >= record.steps.size() || record.steps[index].check.status == DuelSession::Status::WAITING || !replay->restore(checkpoint->snapshot))
			{
				return std::unexpected{Failure{.reason = Mismatch::CHECKPOINT, .step = index}};
			}
			const auto& expected = record.steps[index].check;
			const auto actual = MatchRecord::capture(*replay, replay->current_status().value());
			if (const auto mismatch = compare(expected, actual, true))
			{
				return std::unexpected{Failure{.reason = *mismatch, .step = index}};
			}
			begin = index + 1;
		}

		for (auto index = begin; index < record.steps.size(); ++index)
		{
			const auto& [input, expected] = record.steps[index];
			const auto invalid = std::unexpected{Failure{.reason = Mismatch::INPUT, .step = index}};
			result_type<DuelSession::Status> result{};

			if (std::holds_alternative<MatchRecord::Initialize>(input))
			{
				if (index != 0)
				{
					return invalid;
				}
				result = replay->initialize();
			}
			else if (const auto* action = std::get_if<CatalogActionPayload>(&input))
			{
				// 校验完整权威参数,避免记录中的非法动作进入执行
				if (const auto entries = replay->expand(catalog_action_of(*action));
					!entries ||
					!std::ranges::any_of(
						*entries,
						[&](const CatalogEntry& entry) noexcept -> bool
						{
							return entry.available && entry.action == *action;
						}
					)
				)
				{
					return invalid;
				}
				result = replay->start(*action);
			}
			else if (const auto* answer = std::get_if<MatchRecord::Reply>(&input))
			{
				const auto request = replay->pending();
				if (!request || request->player != answer->player || request->payload.index() != answer->decision)
				{
					return invalid;
				}

				result = replay->reply(answer->player, request->id, answer->indices);
				if (!result && replay->current_status() == DuelSession::Status::WAITING)
				{
					return invalid;
				}
			}
			else
			{
				const auto& snapshot = std::get<MatchRecord::restore_type>(input);
				if (!snapshot || !replay->restore(*snapshot))
				{
					return invalid;
				}
				result = replay->current_status().value();
			}

			std::ignore = replay->take_disclosures();
			if (const auto mismatch = compare(expected, MatchRecord::capture(*replay, result)))
			{
				return std::unexpected{Failure{.reason = *mismatch, .step = index}};
			}
		}
		return replay;
	}
}
