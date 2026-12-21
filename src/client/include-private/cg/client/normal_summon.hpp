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
		std::vector<tribute_type> pool_;
		utility::EnumMask<domain::FieldColumn> empty_;

		[[nodiscard]] auto location(const tribute_type& tribute) const noexcept -> flow::CardLocation;
		[[nodiscard]] auto can_place(domain::FieldColumn column, std::span<const tribute_type> selected) const noexcept -> bool;
		[[nodiscard]] auto can_finish(const requirements_type& requirements, std::span<const tribute_type> selected) const noexcept -> bool;

	public:
		explicit SummonField(const flow::PlayerView& view) noexcept;

		[[nodiscard]] auto summonable(const flow::ActionContext& actions) const noexcept -> Session::cards_type;
		auto choices(const requirements_type& requirements, SummonDraft& draft) const noexcept -> void;
		[[nodiscard]] auto ordered_tributes(const SummonDraft& draft) const noexcept -> Session::cards_type;
	};
}
