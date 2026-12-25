#include <cg/flow/match_record.hpp>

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

		// 选定额外实例或格位时卡片可能尚未移动,也要能发现同名换卡或答复顺序偏差
		if (const auto& pending = wait_.question())
		{
			mix(std::to_underlying(pending->kind()));
			mix(std::to_underlying(pending->player()));
			const auto slot = [&](const domain::AnyMonsterLocation& location) noexcept -> void
			{
				mix(std::to_underlying(domain::zone_of(location)));
				mix(std::to_underlying(*domain::column_of(location)));
			};

			const auto mix_xyz = [&](const dsl::SummonProcedureRef route, const execution::XyzSelection& selection) noexcept -> void
			{
				mix(static_cast<std::uint64_t>(route.code));
				mix(route.index);
				mix(selection.requirement.overlay);
				mix(selection.requirement.count);
				mix(selection.requirement.candidates.size());
				for (const auto& candidate: selection.requirement.candidates)
				{
					slot(candidate);
					const auto* card = query.select_location_card(pending->player(), candidate);
					mix(duel_.handles().handle_of(*card).value().raw());
				}
			};

			if (const auto* procedures = std::get_if<execution::XyzProcedureDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(procedures->card).value().raw());
				mix(procedures->candidates.size());
				for (const auto& choice: procedures->candidates)
				{
					mix_xyz(choice.route, choice.selection);
				}
			}
			else if (const auto* xyz = std::get_if<execution::XyzMaterialDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(xyz->card).value().raw());
				mix_xyz(xyz->route, xyz->selection.get());
			}
			else if (const auto* link = std::get_if<execution::LinkMaterialDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(link->card).value().raw());
				const auto& selection = link->selection.get();
				mix(selection.required);
				mix(selection.requirement.target.value());
				mix(selection.requirement.min_materials);
				mix(selection.requirement.max_materials);
				for (const auto& candidate: selection.requirement.candidates)
				{
					slot(candidate);
					const auto* card = query.select_location_card(pending->player(), candidate);
					mix(duel_.handles().handle_of(*card).value().raw());
				}
			}
			else if (const auto* synchro = std::get_if<execution::SynchroMaterialDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(synchro->card).value().raw());
				const auto& selection = synchro->selection.get();
				mix(selection.required);
				for (const auto& candidate: selection.requirement.candidates)
				{
					slot(candidate.location);
					mix(candidate.level);
					mix(candidate.tuner);
				}
			}
			else if (const auto* locations = std::get_if<execution::MonsterLocationDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(locations->card).value().raw());
				for (const auto& location: locations->candidates)
				{
					slot(location);
				}
			}
			else if (const auto* position = std::get_if<execution::MonsterPositionDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(position->card).value().raw());
			}
			else if (const auto* cards = std::get_if<execution::CardSelectionDecision>(&*pending);
				cards && cards->kind == execution::CardSelectionKind::OWN_EXTRA_DECK)
			{
				for (const auto card: cards->candidates)
				{
					mix(duel_.handles().handle_of(card).value().raw());
				}
			}
			else if (const auto* overlays = std::get_if<execution::OverlaySelectionDecision>(&*pending))
			{
				mix(duel_.handles().handle_of(overlays->host).value().raw());
				for (const auto card: overlays->candidates)
				{
					mix(duel_.handles().handle_of(card).value().raw());
				}
			}
		}

		return result;
	}

	auto MatchRecord::capture(const DuelSession& session, const DuelSession::Progress& progress) noexcept -> Check
	{
		return
		{
				.status = progress.status,
				.error = progress.execution_error ? std::optional{progress.execution_error->reason} : std::nullopt,
				.hash = session.hash(),
				.random_hash = session.random_hash(),
				.order_hash = session.order_hash(),
		};
	}

	auto MatchReplay::run(
		const DecisionId::session_type session,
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
			if (index >= record.steps.size() || record.steps[index].check.status == SessionStatus::WAITING || !replay->restore(checkpoint->snapshot))
			{
				return std::unexpected{Failure{.reason = Mismatch::CHECKPOINT, .step = index}};
			}

			const auto& expected = record.steps[index].check;
			const auto actual = MatchRecord::capture(*replay, {.status = replay->current_status().value(), .execution_error = std::nullopt});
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
			DuelSession::progress_result_type result{};

			if (std::holds_alternative<MatchRecord::Initialize>(input))
			{
				if (index != 0)
				{
					return invalid;
				}

				result = replay->initialize();
			}
			else if (const auto* action = std::get_if<DuelAction>(&input))
			{
				result = replay->start(*action);
			}
			else if (const auto* answer = std::get_if<MatchRecord::Reply>(&input))
			{
				const auto& question = replay->wait_.question();
				if (!question || question->kind() != answer->decision)
				{
					return invalid;
				}

				result = replay->reply(answer->player, replay->id_, answer->indices);
			}
			else
			{
				const auto& snapshot = std::get<MatchRecord::restore_type>(input);
				if (!snapshot || !replay->restore(*snapshot))
				{
					return invalid;
				}
				result = DuelSession::Progress{.status = replay->current_status().value(), .execution_error = std::nullopt};
			}

			if (!result)
			{
				return invalid;
			}

			std::ignore = replay->take_disclosures();

			if (const auto mismatch = compare(expected, MatchRecord::capture(*replay, *result)))
			{
				return std::unexpected{Failure{.reason = *mismatch, .step = index}};
			}
		}
		return replay;
	}
}
