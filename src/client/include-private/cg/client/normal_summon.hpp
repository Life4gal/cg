#pragma once

#include <span>

#include <cg/client/session.hpp>

namespace cg::client
{
	// 由单席视图临时构造,只读各怪兽区的占位与控制者
	class SummonField
	{
	public:
		using tribute_type = execution::NormalSummonTribute;
		using requirements_type = execution::NormalSummonRequirementList;

	private:
		domain::Player player_;
		execution::ExtraSummonField occupied_;
		// 双方场上的怪兽按祭品顺序排列,can_finish优先尝试能腾出己方主怪兽区的祭品
		std::vector<tribute_type> pool_;
		// 解放前己方主怪兽区的空列,已选祭品腾出的列由can_place另行判断
		utility::EnumMask<domain::FieldColumn> empty_;

		[[nodiscard]] auto location(const tribute_type& tribute) const noexcept -> flow::CardLocation;
		[[nodiscard]] auto can_place(domain::FieldColumn column, std::span<const tribute_type> selected) const noexcept -> bool;
		// 固定已选祭品,检查能否补齐某一组要求并找到落点
		[[nodiscard]] auto can_finish(const requirements_type& requirements, std::span<const tribute_type> selected) const noexcept -> bool;

	public:
		explicit SummonField(const flow::PlayerView& view) noexcept;

		[[nodiscard]] auto empty_columns() const noexcept -> std::vector<domain::FieldColumn>;
		[[nodiscard]] auto summonable(const flow::ActionContext& actions) const noexcept -> Session::cards_type;
		[[nodiscard]] auto can_special_summon(const flow::SpecialSummonRouteView& route) const noexcept -> bool;
		auto special_choices(SpecialSummonDraft& draft) const noexcept -> void;
		[[nodiscard]] auto special_summonable(const flow::ActionContext& actions) const noexcept -> Session::cards_type;
		auto choices(const requirements_type& requirements, NormalSummonDraft& draft) const noexcept -> void;
	};
}
