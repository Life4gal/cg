#include <cg/flow/duel.hpp>

#include <algorithm>
#include <ranges>

#include <cg/utility/functional.hpp>
#include <cg/state/modify.hpp>
#include <cg/flow/summon/normal_summon_procedure.hpp>
#include <cg/flow/summon/special_summon_procedure.hpp>
#include <cg/flow/summon/synchro_summon_procedure.hpp>
#include <cg/flow/summon/xyz_summon_procedure.hpp>
#include <cg/flow/summon/link_summon_procedure.hpp>

namespace cg::flow
{
	auto Duel::prepare_summon(const NormalSummonAction& action) const noexcept -> result_type<SummonPlan>
	{
		const auto monster = handles_.resolve(action.card);

		if (action.type != domain::NormalSummonType::SUMMON && action.type != domain::NormalSummonType::SET)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid normal summon type");
		}
		if (!monster)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unknown summon handle");
		}
		if (action.tributes.size() > execution::NormalSummonTribute::max_count)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "too many tributes");
		}

		state::reference_slots_type materials{};
		materials.reserve(action.tributes.size());
		for (const auto handle: action.tributes)
		{
			const auto tribute = handles_.resolve(handle);
			if (!tribute)
			{
				return fail(domain::RejectReason::INVALID_TARGET, "unknown tribute handle");
			}

			materials.push_back(*tribute);
		}

		// 权威记录使用规范顺序:己方在前,每方按主怪兽区、额外怪兽区及列排列
		if (const auto position = [player = turn_.turn_player()](const state::reference_slot_type tribute) noexcept -> execution::NormalSummonTribute
			{
				return execution::normal_summon_tribute(player, tribute);
			};
			!std::ranges::is_sorted(materials, {}, position))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute order");
		}

		if (auto check = check_normal_summon(*monster, action.column, materials);
			!check)
		{
			return std::unexpected{std::move(check.error())};
		}

		return normal_summon_plan(*monster, action.column, action.type, std::move(materials));
	}

	auto Duel::prepare_summon(SpecialSummonAction& action) const noexcept -> result_type<SummonPlan>
	{
		if (auto check = check_summon_phase();
			!check.has_value())
		{
			return std::unexpected{std::move(check.error())};
		}

		const auto player = turn_.turn_player();
		const auto source = handles_.resolve(action.card);
		if (!source.has_value() || !source->get().code())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unknown special summon handle");
		}
		if (source->get().controller() != player)
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		// 参数决定检查哪种手续,各手续还须核对所指路线
		return std::visit(
			utility::Overloaded
			{
					[&](const SpecialSummonAction::input_type& inputs) noexcept -> result_type<SummonPlan>
					{
						return SpecialSummonProcedure::prepare(*source, action, inputs, handles_, state_, executor_);
					},
					[&](SpecialSummonAction::synchro_materials_type& selection) noexcept -> result_type<SummonPlan>
					{
						return SynchroSummonProcedure::prepare(*source, action, selection, handles_, state_, executor_);
					},
					[&](SpecialSummonAction::link_materials_type& selection) noexcept -> result_type<SummonPlan>
					{
						return LinkSummonProcedure::prepare(*source, action, selection, handles_, state_, executor_);
					},
					[&](SpecialSummonAction::xyz_materials_type& selection) noexcept -> result_type<SummonPlan>
					{
						return XyzSummonProcedure::prepare(*source, action, selection, handles_, state_, executor_);
					}
			},
			action.parameters
		);
	}

	auto Duel::prepare_summon(const FlipSummonAction& action) const noexcept -> result_type<SummonPlan>
	{
		const auto card = handles_.resolve(action.card);
		if (!card)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "unknown monster handle");
		}
		if (auto check = can_flip_summon(*card); !check)
		{
			return std::unexpected{std::move(check.error())};
		}

		return FlipSummonPlan{*card};
	}

	auto Duel::normal_summon_plan(
		const state::reference_slot_type card,
		const domain::FieldColumn column,
		const domain::NormalSummonType type,
		state::reference_slots_type tributes
	) const noexcept -> NormalSummonPlan
	{
		return
		{
				.player = turn_.turn_player(),
				.card = card,
				.position = type == domain::NormalSummonType::SET ? domain::Position::FACE_DOWN_DEFENSE : domain::Position::FACE_UP_ATTACK,
				.consume_turn_limit = true,
				.submission = NormalSummonPlan::Submission{.column = column, .tributes = std::move(tributes)}
		};
	}

	auto Duel::choose_effect_summon(const execution::PendingAction& action, const state::CardRelation& source) noexcept -> execution::Task<std::optional<SummonPlan>>
	{
		if (const auto* request = std::get_if<execution::AdditionalNormalSummonRequestAction>(&action))
		{
			if (request->consume_turn_limit && (request->player != turn_.turn_player() || turn_state_.normal_summoned))
			{
				co_return std::nullopt;
			}

			const NormalSummonProcedure procedure{state_, executor_.state_resolver(), decisions_};
			if (auto choice = co_await procedure.choose_target(*request))
			{
				co_return *std::move(choice);
			}
		}
		else if (const auto* synchro = std::get_if<execution::SynchroSummonRequestAction>(&action))
		{
			const execution::SynchroSummonRules rules{state_, executor_.card_set(), executor_.state_resolver(), executor_.interpreter()};
			if (auto choice = co_await SynchroSummonProcedure::choose_target(rules, decisions_, synchro->player, source))
			{
				co_return *std::move(choice);
			}
		}
		else if (const auto* xyz = std::get_if<execution::XyzSummonRequestAction>(&action))
		{
			const execution::XyzSummonRules rules{state_, executor_.card_set(), executor_.state_resolver(), executor_.interpreter()};
			if (auto choice = co_await XyzSummonProcedure::choose_target(rules, decisions_, xyz->player))
			{
				co_return *std::move(choice);
			}
		}
		else if (const auto* link = std::get_if<execution::LinkSummonRequestAction>(&action))
		{
			const execution::LinkSummonRules rules{state_, executor_.card_set(), executor_.state_resolver(), executor_.interpreter()};
			if (auto choice = co_await LinkSummonProcedure::choose_target(rules, decisions_, link->player, source))
			{
				co_return *std::move(choice);
			}
		}

		co_return std::nullopt;
	}

	auto Duel::place_summon(SummonPlan& plan, execution::PendingEventList& events) noexcept -> execution::Task<result_type<SummonPlacement>>
	{
		// 通常召唤
		if (auto* normal = std::get_if<NormalSummonPlan>(&plan))
		{
			const NormalSummonProcedure procedure{state_, executor_.state_resolver(), decisions_};
			co_return co_await procedure.place(*normal, turn_state_.normal_summoned, events);
		}
		// 反转召唤
		if (const auto* flip = std::get_if<FlipSummonPlan>(&plan))
		{
			state::Modify modify{state_};

			const auto from = flip->card.get().placement();
			modify.flip_summon(modify.acquire(flip->card));

			co_return SummonAttempt
			{
					.card = flip->card,
					.method = domain::SummonMethod::FLIP,
					.from = from,
					.materials = {},
					.limit = std::nullopt
			};
		}
		// 规则特招
		if (auto* script = std::get_if<ScriptSpecialSummonPlan>(&plan))
		{
			co_return co_await SpecialSummonProcedure::place(*script, state_, executor_, events);
		}
		// 同调召唤
		if (auto* synchro = std::get_if<SynchroSummonPlan>(&plan))
		{
			co_return co_await SynchroSummonProcedure::place(*synchro, state_, executor_, decisions_, events);
		}
		// 超量召唤
		if (auto* xyz = std::get_if<XyzSummonPlan>(&plan))
		{
			co_return co_await XyzSummonProcedure::place(*xyz, state_, executor_, decisions_);
		}
		// 连接召唤
		if (auto* link = std::get_if<LinkSummonPlan>(&plan))
		{
			co_return co_await LinkSummonProcedure::place(*link, state_, executor_, decisions_, events);
		}

		co_return fail(domain::RejectReason::INVALID_TARGET, "unsupported summon procedure");
	}
}
