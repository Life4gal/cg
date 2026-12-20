#pragma once

#include <optional>
#include <span>
#include <vector>

#include <cg/state/state.hpp>

namespace cg::execution
{
	class CardStateResolver;

	// 主动召唤与效果召唤共用的手续,不涉及回合、优先权或召唤次数
	class NormalSummonRules
	{
	public:
		using material_sets_type = std::vector<state::reference_slots_type>;

	private:
		// 借用本局的状态
		std::reference_wrapper<const state::State> state_;
		// 同一局的属性解析器
		std::reference_wrapper<const CardStateResolver> resolver_;
		// 基于哪个玩家的视角
		domain::Player player_;

		[[nodiscard]] auto tribute_source_of(state::reference_slot_type card) const noexcept -> std::optional<domain::SummonMaterialSource>;

	public:
		NormalSummonRules(const state::State& state, const CardStateResolver& resolver, domain::Player player) noexcept;

		[[nodiscard]] auto eligible(state::reference_slot_type card) const noexcept -> bool;

		[[nodiscard]] auto can_place(domain::FieldColumn column, std::span<const state::reference_slot_type> tributes) const noexcept -> bool;

		[[nodiscard]] auto accepts_tributes(state::reference_slot_type card, std::span<const state::reference_slot_type> tributes) const noexcept -> bool;

		// 主动目录保留不可用项,效果选卡只提供至少有一个合法落点的组合
		[[nodiscard]] auto material_sets(state::reference_slot_type card) const noexcept -> material_sets_type;

		[[nodiscard]] auto legal_material_sets(state::reference_slot_type card) const noexcept -> material_sets_type;
	};
}
