#pragma once

#include <expected>
#include <optional>
#include <string_view>
#include <span>
#include <vector>

#include <cg/dsl/summon_procedure.hpp>
#include <cg/dsl/special_summon_route.hpp>

#include <cg/state/state.hpp>

#include <cg/execution/summon/synchro.hpp>

namespace cg::dsl
{
	class CardScript;
}

namespace cg::content
{
	class CardSet;
}

namespace cg::flow
{
	class SynchroSummonProcedure;
}

namespace cg::execution
{
	class Interpreter;
	class CardStateResolver;

	// 借用局内对象,不依赖优先权、回合方或玩家输入
	class SynchroSummonRules
	{
		friend flow::SynchroSummonProcedure;

	public:
		class Target
		{
		public:
			state::reference_slot_type card;
			dsl::SummonProcedureRef route;
		};

		[[nodiscard]] static auto collect_field_occupancy(const state::State& state, domain::Player player) noexcept -> ExtraSummonField;

		[[nodiscard]] static auto build_requirement(
			state::reference_slot_type source,
			const dsl::SynchroProcedure& procedure,
			std::span<const state::reference_slot_type> candidates,
			const CardStateResolver& resolver,
			const Interpreter& interpreter
		) noexcept -> SynchroRequirement;

		// 只用于按效果选择额外怪兽,主动操作可显式指定路线
		[[nodiscard]] static auto effect_route(const dsl::CardScript& script) noexcept -> std::expected<dsl::SummonProcedureRef, std::string_view>;

	private:
		std::reference_wrapper<const state::State> state_;
		std::reference_wrapper<const content::CardSet> cards_;
		std::reference_wrapper<const CardStateResolver> resolver_;
		std::reference_wrapper<const Interpreter> interpreter_;

		// 遍历规则只定义一次,调用方可在找到首个目标时停止
		template<typename Visitor>
			requires std::is_invocable_r_v<bool, Visitor, SynchroSummonRules::Target>
		auto visit_available_targets(domain::Player player, const state::CardRelation& required, Visitor visit) const noexcept -> void;

	public:
		SynchroSummonRules(const state::State& state, const content::CardSet& cards, const CardStateResolver& resolver, const Interpreter& interpreter) noexcept;

		[[nodiscard]] auto build_material_selection(domain::Player player, const Target& target, const state::CardRelation& required) const noexcept -> std::optional<SynchroSelection>;

		[[nodiscard]] auto has_available_target(domain::Player player, const state::CardRelation& required) const noexcept -> bool;

		[[nodiscard]] auto available_targets(domain::Player player, const state::CardRelation& required) const noexcept -> std::vector<Target>;
	};
}
