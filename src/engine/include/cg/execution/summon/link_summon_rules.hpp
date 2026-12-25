#pragma once

#include <functional>
#include <optional>
#include <span>
#include <vector>

#include <cg/dsl/special_summon_route.hpp>
#include <cg/dsl/summon_procedure.hpp>
#include <cg/execution/summon/extra_summon_rules.hpp>
#include <cg/execution/summon/link.hpp>

namespace cg::content
{
	class CardSet;
}

namespace cg::execution
{
	class Interpreter;

	class LinkSummonRules
	{
	public:
		class Target
		{
		public:
			state::reference_slot_type card;
			dsl::SummonProcedureRef route;
		};

		[[nodiscard]] static auto collect_field(const state::State& state, domain::Player player, const CardStateResolver& resolver) noexcept -> LinkField;

		// 投影给玩家时筛选全场己方候选,校验提交时只筛选请求中的实例
		// 保留输入顺序和重复项,由 LinkRequirement::accepts 拒绝重复选材
		[[nodiscard]] static auto build_requirement(
			state::reference_slot_type source,
			const dsl::LinkProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const CardStateResolver& resolver,
			const Interpreter& interpreter
		) noexcept -> LinkRequirement;

	private:
		std::reference_wrapper<const state::State> state_;
		std::reference_wrapper<const content::CardSet> cards_;
		std::reference_wrapper<const CardStateResolver> resolver_;
		std::reference_wrapper<const Interpreter> interpreter_;

		template<typename Visitor>
			requires std::is_invocable_r_v<bool, Visitor, LinkSummonRules::Target>
		auto visit_available_targets(domain::Player player, const state::CardRelation& required, Visitor visitor) const noexcept -> void;

	public:
		LinkSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept;

		[[nodiscard]] auto build_material_selection(domain::Player player, const Target& target, const state::CardRelation& required) const noexcept -> std::optional<LinkSelection>;

		[[nodiscard]] auto available_targets(domain::Player player, const state::CardRelation& required) const noexcept -> std::vector<Target>;

		[[nodiscard]] auto has_available_target(domain::Player player, const state::CardRelation& required) const noexcept -> bool;
	};
}
