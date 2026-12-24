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
		using value_type = typename Cards::value_type;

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

	// 两种超量手续都只提交直接素材,例如无限叠放在新星上时只选新星,其原有素材由状态层承接
	template<typename Cards>
	class XyzMaterials
	{
	public:
		using cards_type = Cards;
		using value_type = typename Cards::value_type;

		cards_type cards;

		[[nodiscard]] constexpr auto operator==(const XyzMaterials&) const noexcept -> bool = default;
	};

	// 只提交直接素材,贡献分配由单组规则判定,不随请求或记录保存
	template<typename Cards>
	class LinkMaterials
	{
	public:
		using cards_type = Cards;
		using value_type = typename Cards::value_type;

		cards_type cards;

		[[nodiscard]] constexpr auto operator==(const LinkMaterials&) const noexcept -> bool = default;
	};

	template<typename Cards>
	class SpecialSummonParameters : public std::variant<
				ProcedureInputs<Cards>,
				SynchroMaterials<Cards>,
				XyzMaterials<Cards>,
				LinkMaterials<Cards>
			>
	{
	public:
		using inputs_type = ProcedureInputs<Cards>;

		using synchro_materials_type = SynchroMaterials<Cards>;
		using xyz_materials_type = XyzMaterials<Cards>;
		using link_materials_type = LinkMaterials<Cards>;

		using std::variant<
			inputs_type,
			synchro_materials_type,
			xyz_materials_type,
			link_materials_type
		>::variant;
	};
}
