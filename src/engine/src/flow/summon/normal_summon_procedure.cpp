#include <cg/flow/summon/normal_summon_procedure.hpp>

#include <algorithm>
#include <array>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/summon/normal_summon_rules.hpp>
#include <cg/execution/decision_driver.hpp>

namespace cg::flow
{
	auto NormalSummonProcedure::select_tributes(const NormalSummonPlan& plan) const noexcept -> execution::Task<std::optional<state::reference_slots_type>>
	{
		const auto player = plan.player;
		const execution::NormalSummonRules rules{state_, resolver_, player};

		auto sets = rules.legal_material_sets(plan.card);
		state::reference_slots_type selected{};
		while (!sets.empty())
		{
			state::reference_slots_type candidates{};
			bool can_finish = false;

			for (const auto& materials: sets)
			{
				can_finish = can_finish || materials.empty();
				for (const auto material: materials)
				{
					if (!std::ranges::contains(candidates, material))
					{
						candidates.push_back(material);
					}
				}
			}

			if (candidates.empty())
			{
				co_return selected;
			}

			// 二选组合齐全时一次选两只
			// 若某组不能腾位,逐只选择并只保留能完成的后续组合
			const auto pairs = candidates.size() * (candidates.size() - 1) / 2;
			const auto any_pair = sets.size() == pairs && std::ranges::all_of(
				                      sets,
				                      [](const state::reference_slots_type& set) noexcept -> bool
				                      {
					                      return set.size() == 2;
				                      }
			                      );
			const auto count = any_pair ? 2uz : 1uz;
			const auto choice = co_await decisions_.get().ask<execution::CardSelectionDecision>(
				{
						.player = player,
						.kind = execution::CardSelectionKind::ORDINARY,
						.min = can_finish ? 0uz : count,
						.max = count,
						.candidates = candidates,
				}
			);

			if (!choice)
			{
				co_return std::nullopt;
			}
			if (choice->empty())
			{
				co_return selected;
			}

			selected.append_range(*choice);
			if (any_pair)
			{
				co_return selected;
			}

			const auto picked = *choice->begin();
			std::erase_if(
				sets,
				[picked](const state::reference_slots_type& materials) noexcept -> bool
				{
					return !std::ranges::contains(materials, picked);
				}
			);

			for (state::reference_slots_type& materials: sets)
			{
				std::erase(materials, picked);
			}
		}

		co_return std::nullopt;
	}

	NormalSummonProcedure::NormalSummonProcedure(
		state::State& state,
		const execution::CardStateResolver& resolver,
		const execution::DecisionDriver& decisions
	) noexcept
		: state_{state},
		  resolver_{resolver},
		  decisions_{decisions} {}

	auto NormalSummonProcedure::choose_target(const execution::AdditionalNormalSummonRequestAction& request) const noexcept -> execution::Task<std::optional<NormalSummonPlan>>
	{
		if (request.positions.empty() || !request.positions.subtract(domain::normal_summon_positions).empty())
		{
			co_return std::nullopt;
		}

		const execution::NormalSummonRules rules{state_, resolver_, request.player};

		state::reference_slots_type candidates{};
		for (const auto card: request.candidates)
		{
			if (!rules.legal_material_sets(card).empty())
			{
				candidates.push_back(card);
			}
		}

		if (candidates.empty())
		{
			co_return std::nullopt;
		}

		const auto selected = co_await decisions_.get().ask<execution::CardSelectionDecision>(
			{
					.player = request.player,
					.kind = execution::CardSelectionKind::ORDINARY,
					.min = request.optional ? 0uz : 1uz,
					.max = 1,
					.candidates = candidates,
			}
		);
		if (!selected || selected->empty())
		{
			co_return std::nullopt;
		}

		const auto card = *selected->begin();
		auto position = *request.positions.begin();
		if (request.positions.size() > 1)
		{
			std::array<domain::Position, domain::normal_summon_positions.size()> choices{};
			std::ranges::copy(request.positions, choices.begin());

			const auto choice = co_await decisions_.get().ask<execution::MonsterPositionDecision>(
				{
						.player = request.player,
						.card = execution::Card{card},
						.candidates = std::span{choices}.first(request.positions.size()),
				}
			);
			if (!choice)
			{
				co_return std::nullopt;
			}

			position = *choice;
		}

		co_return NormalSummonPlan
		{
				.player = request.player,
				.card = card,
				.position = position,
				.consume_turn_limit = request.consume_turn_limit,
				.submission = std::nullopt
		};
	}

	auto NormalSummonProcedure::place(NormalSummonPlan& plan, bool& normal_summoned, execution::PendingEventList& events) const noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		// 本环可能提出多次请求,执行到这里时才知道前一次是否占用了通召权
		if (plan.consume_turn_limit && normal_summoned)
		{
			co_return SummonSkipped{};
		}

		state::reference_slots_type tributes;
		std::optional<domain::FieldColumn> column;
		if (plan.submission)
		{
			tributes = std::move(plan.submission->tributes);
			column = plan.submission->column;
		}
		else
		{
			auto selected = co_await select_tributes(plan);
			if (!selected.has_value())
			{
				co_return SummonSkipped{};
			}

			tributes = *std::move(selected);
		}

		const auto from = plan.card.get().placement();
		if (plan.consume_turn_limit)
		{
			normal_summoned = true;
		}

		state::Modify modify{state_};

		const auto first = events.size();
		for (const auto tribute: tributes)
		{
			modify.move_to_graveyard(modify.acquire(tribute), {domain::Reason::RELEASE});
			events.emplace_back(domain::EventCode::RELEASED, tribute);
			events.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, tribute);
		}
		events.group_from(first);
		events.break_effect(events.size());

		if (!column)
		{
			const state::Query query{state_};

			const auto zones = query.collect_monster_empty_zone(plan.player) | std::ranges::to<std::vector<domain::AnyMonsterLocation>>();
			const auto location = co_await decisions_.get().ask<execution::MonsterLocationDecision>(
				{
						.player = plan.player,
						.card = execution::Card{plan.card},
						.candidates = zones,
				}
			);
			if (!location.has_value())
			{
				co_return fail(domain::RejectReason::RESOLUTION_FAILED, "invalid normal summon destination");
			}

			column = std::get<domain::MonsterLocation>(*location).column;
		}

		modify.place(modify.acquire(plan.card), domain::MonsterPlacement{.column = *column, .position = plan.position});
		if (plan.position == domain::Position::FACE_DOWN_DEFENSE)
		{
			events.emplace_back(domain::EventCode::MONSTER_SET, plan.card);
			co_return SummonSet{};
		}

		co_return SummonAttempt
		{
				.card = plan.card,
				.method = tributes.empty() ? domain::SummonMethod::NORMAL : domain::SummonMethod::TRIBUTE,
				.from = from,
				.materials = std::move(tributes),
				.limit = std::nullopt
		};
	}
}
