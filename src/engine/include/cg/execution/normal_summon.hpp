#pragma once

#include <expected>
#include <functional>
#include <span>
#include <vector>

#include <cg/domain/reject_reason.hpp>

#include <cg/state/state.hpp>

#include <cg/execution/normal_summon_requirement.hpp>

namespace cg::execution
{
	class CardStateResolver;

	[[nodiscard]] auto normal_summon_tribute(domain::Player player, state::reference_slot_type card) noexcept -> NormalSummonTribute;

	// 主动召唤与效果召唤共用的手续,不涉及回合、优先权或召唤次数
	class NormalSummonRules
	{
	public:
		using material_sets_type = std::vector<state::reference_slots_type>;

		using result_type = std::expected<void, domain::RejectReason>;

	private:
		// 借用本局的状态
		std::reference_wrapper<const state::State> state_;
		// 同一局的属性解析器
		std::reference_wrapper<const CardStateResolver> resolver_;
		// 基于哪个玩家的视角
		domain::Player player_;

	public:
		NormalSummonRules(const state::State& state, const CardStateResolver& resolver, domain::Player player) noexcept;

		[[nodiscard]] auto eligible(state::reference_slot_type card) const noexcept -> bool;

		[[nodiscard]] auto check_placement(
			state::reference_slot_type card,
			domain::FieldColumn column,
			std::span<const state::reference_slot_type> tributes
		) const noexcept -> result_type;

		// 主动目录保留不可用项,效果选卡只提供至少有一个合法落点的组合
		[[nodiscard]] auto material_sets(state::reference_slot_type card) const noexcept -> material_sets_type;

		[[nodiscard]] auto legal_material_sets(state::reference_slot_type card) const noexcept -> material_sets_type;
	};
}
