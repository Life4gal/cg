#pragma once

#include <cg/state/state.hpp>

#include <cg/execution/summon/extra_summon_field.hpp>

namespace cg::execution
{
	class CardStateResolver;

	class ExtraSummonRules
	{
	public:
		// 只接受已在主怪兽区或额外怪兽区的实例,保留区域类型以区分同列的两个格位
		[[nodiscard]] static auto slot_of(state::reference_slot_type card) noexcept -> domain::AnyMonsterLocation;

		// 读取选材前的占用情况,计算落点时再扣除本次素材腾出的格位
		[[nodiscard]] static auto collect_field_occupancy(const state::State& state, domain::Player player) noexcept -> ExtraSummonField;

		// 只检查己方控制、表侧表示等共用条件,各手续再检查等级、角色和卡文限制
		[[nodiscard]] static auto eligible_material(state::reference_slot_type card, domain::Player player, const CardStateResolver& resolver) noexcept -> bool;

		// 仅对同一角色的素材排序,保持手续本身要求的角色顺序
		static auto order_materials(std::span<state::reference_slot_type> materials) noexcept -> void;
	};
}
