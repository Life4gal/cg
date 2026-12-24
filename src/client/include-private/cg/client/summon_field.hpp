#pragma once

#include <span>

#include <cg/client/session.hpp>

namespace cg::client
{
	// 由单席视图临时构造,只读各怪兽区的占位、控制者与公开箭头
	class SummonField
	{
	public:
		using tribute_type = execution::NormalSummonTribute;
		using requirements_type = execution::NormalSummonRequirementList;

	private:
		domain::Player player_;
		execution::ExtraSummonField occupied_;
		execution::LinkField links_;

		// 双方场上的怪兽按祭品顺序排列,优先尝试能腾出己方主怪兽区的祭品
		std::vector<tribute_type> pool_;
		// 解放前己方主怪兽区的空列,已选祭品腾出的列另行判断
		utility::EnumMask<domain::FieldColumn> empty_;

		// 通常召唤与盖放的祭品和落点
		[[nodiscard]] auto tribute_location(const tribute_type& tribute) const noexcept -> flow::CardLocation;
		[[nodiscard]] auto can_place_normal_summon(domain::FieldColumn column, std::span<const tribute_type> selected) const noexcept -> bool;
		[[nodiscard]] auto can_complete_normal_summon(const requirements_type& requirements, std::span<const tribute_type> selected) const noexcept -> bool;

		// 菜单只需找到一解,草稿还需收集所有可继续的素材和当前落点
		auto link_choices(const execution::LinkRequirement& requirement, SpecialSummonDraft* draft) const noexcept -> bool;

	public:
		explicit SummonField(const flow::PlayerView& view) noexcept;

		// 通常召唤与盖放
		[[nodiscard]] auto normal_summon_candidates(const flow::ActionContext& actions) const noexcept -> Session::cards_type;
		auto update_normal_summon_choices(const requirements_type& requirements, NormalSummonDraft& draft) const noexcept -> void;

		// 主动特殊召唤
		[[nodiscard]] auto can_special_summon(const flow::SpecialSummonRouteView& route) const noexcept -> bool;
		[[nodiscard]] auto special_summon_candidates(const flow::ActionContext& actions) const noexcept -> Session::cards_type;
		auto update_special_summon_choices(SpecialSummonDraft& draft) const noexcept -> void;
	};
}
