#pragma once

#include <variant>
#include <vector>

namespace cg::execution
{
	// 非素材输入按定义顺序分组,保留无输入和空选一组的区别
	template<typename Cards>
	class ProcedureInputs
	{
	public:
		using cards_type = Cards;

		using groups_type = std::vector<Cards>;

		groups_type groups;

		[[nodiscard]] constexpr auto operator==(const ProcedureInputs&) const noexcept -> bool = default;
	};

	// 单调整手续的角色由提交者指定,各层分别使用位置或权威句柄
	template<typename Cards>
	class SynchroMaterials
	{
	public:
		using cards_type = Cards;

		using value_type = typename Cards::value_type;

		value_type tuner;
		cards_type non_tuners;

		[[nodiscard]] constexpr auto operator==(const SynchroMaterials&) const noexcept -> bool = default;
	};

	template<typename Cards>
	class SpecialSummonParameters : public std::variant<
				ProcedureInputs<Cards>,
				SynchroMaterials<Cards>
			>
	{
	public:
		using inputs_type = ProcedureInputs<Cards>;

		using synchro_materials_type = SynchroMaterials<Cards>;

		using std::variant<
			inputs_type,
			synchro_materials_type
		>::variant;
	};
}
