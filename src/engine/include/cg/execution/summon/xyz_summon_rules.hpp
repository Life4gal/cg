#pragma once

#include <functional>
#include <span>
#include <vector>

#include <cg/dsl/summon_procedure.hpp>

#include <cg/execution/summon/extra_summon_rules.hpp>
#include <cg/execution/summon/xyz_procedure_choice.hpp>

namespace cg::content
{
	class CardSet;
}

namespace cg::execution
{
	class Interpreter;

	class XyzSummonRules
	{
	public:
		// 投影给玩家时筛选全场己方候选,校验提交时只筛选请求中的实例
		// 保留输入顺序和重复项,由 XyzRequirement::accepts 拒绝重复选材
		[[nodiscard]] static auto build_requirement(
			state::reference_slot_type source,
			const dsl::XyzProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const CardStateResolver& resolver,
			const Interpreter& interpreter
		) noexcept -> XyzRequirement;

	private:
		std::reference_wrapper<const state::State> state_;
		std::reference_wrapper<const content::CardSet> cards_;
		std::reference_wrapper<const CardStateResolver> resolver_;
		std::reference_wrapper<const Interpreter> interpreter_;

		template<typename Visitor>
			requires std::is_invocable_r_v<bool, Visitor, XyzProcedureChoice>
		auto visit_procedures(domain::Player player, state::reference_slot_type card, Visitor visitor) const noexcept -> void;

		[[nodiscard]] auto can_summon(domain::Player player, state::reference_slot_type card) const noexcept -> bool;

	public:
		XyzSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept;

		[[nodiscard]] auto has_available_target(domain::Player player) const noexcept -> bool;

		[[nodiscard]] auto available_targets(domain::Player player) const noexcept -> state::reference_slots_type;

		[[nodiscard]] auto available_procedures(domain::Player player, state::reference_slot_type card) const noexcept -> std::vector<XyzProcedureChoice>;
	};
}
