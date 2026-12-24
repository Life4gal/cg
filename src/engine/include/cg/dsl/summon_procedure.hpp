#pragma once

#include <variant>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>

#include <cg/dsl/expression.hpp>
#include <cg/dsl/special_summon.hpp>

#include <cg/execution/summon/synchro.hpp>

namespace cg::dsl
{
	// 素材说明
	class MaterialSpec
	{
	public:
		using selector_type = std::variant<
			// 必须是指定卡作为素材
			domain::CardCode,
			// 满足条件即可
			Expression
		>;

		using size_type = domain::DeckLocation::size_type;

		selector_type selector;
		size_type count;

		[[nodiscard]] constexpr auto operator==(const MaterialSpec&) const -> bool = default;
	};

	class MaterialSpecList : public std::vector<MaterialSpec> {};

	// 融合
	class FusionProcedure
	{
	public:
		MaterialSpecList materials;

		[[nodiscard]] constexpr auto operator==(const FusionProcedure&) const -> bool = default;
	};

	// 同调
	class SynchroProcedure
	{
	public:
		using size_type = execution::SynchroRequirement::size_type;

		// 调整
		Expression tuner;
		// 非调整
		Expression non_tuner;

		// 调整恰一只,两个表达式只进一步限制各自角色的候选
		size_type min_non_tuners;
		std::optional<size_type> max_non_tuners;

		[[nodiscard]] constexpr auto operator==(const SynchroProcedure&) const -> bool = default;
	};

	// 同一张卡可以同时定义常规和叠放两条超量路线,各自对应 summons 中的一项
	class XyzProcedure
	{
	public:
		using size_type = MaterialSpec::size_type;

		// 常规超量,例如电子龙·无限要求 3 只 6 星光属性机械族怪兽
		class Standard
		{
		public:
			// 每只素材在选材时的实际等级,超量怪兽的阶级不能用作等级
			domain::LevelRank level;
			// 必须使用的怪兽数,每只都要同时满足等级和material
			size_type count;

			[[nodiscard]] constexpr auto operator==(const Standard&) const -> bool = default;
		};

		// 叠放超量,只选一只符合material的怪兽,无需匹配等级,先承接其原有素材再叠入这只怪兽
		class Overlay
		{
		public:
			// 每位玩家每回合用此手续成功召唤的次数是否限为 1,同名卡按目标卡密共享次数,被无效不占次数
			bool once_per_turn;

			[[nodiscard]] constexpr auto operator==(const Overlay&) const -> bool = default;
		};

		using method_type = std::variant<Standard, Overlay>;


		// 逐只求值的筛选条件,$指当前候选怪兽,例如无限的常规路线检查属性和种族,叠放路线检查新星的卡密
		Expression material;
		// 当前路线的选材方式,由手续定义决定,不能从提交的素材张数推断
		method_type method;

		[[nodiscard]] constexpr auto operator==(const XyzProcedure&) const -> bool = default;
	};

	// 连接
	class LinkProcedure
	{
	public:
		using size_type = MaterialSpec::size_type;

		Expression material;
		// 实际投入的怪兽数,省略上限时由目标的箭头数限定
		size_type min_materials;
		std::optional<size_type> max_materials;

		[[nodiscard]] constexpr auto operator==(const LinkProcedure&) const -> bool = default;
	};

	// 仪式(等级/素材,随原语与语料细化)
	class RitualProcedure
	{
	public:
		Expression material;
		Expression level;

		[[nodiscard]] constexpr auto operator==(const RitualProcedure&) const -> bool = default;
	};

	// 规则特招(效果外文本):卡自身的手续,不需要发动、不入连锁,也不属于效果
	// 其条件/代价/来源区域以及文本明确写出的限制(如once_per_turn)都属于召唤条件的一部分
	// 例如:青眼亚白龙[38517737]的效果外文本`这张卡不能通常召唤.向对手展示手牌的1只「青眼の白龍／青眼白龙」的场合可以特殊召唤.「青眼の亜白龍／青眼亚白龙」的以这个方法所作的特殊召唤1回合只能1次.`
	class RuleSpecialProcedure
	{
	public:
		SpecialSummonSpec spec;
		// 同一卡名每回合只能通过此手续成功特殊召唤一次(显式文本限制)
		bool once_per_turn;

		[[nodiscard]] constexpr auto operator==(const RuleSpecialProcedure&) const -> bool = default;
	};

	class SummonProcedure : public std::variant<
				FusionProcedure,
				SynchroProcedure,
				XyzProcedure,
				LinkProcedure,
				RitualProcedure,
				RuleSpecialProcedure
			> {};

	// 判断这条手续是否参与按卡名共享的成功次数限制,同卡的常规超量路线仍可独立使用
	[[nodiscard]] constexpr auto limited_per_turn(const SummonProcedure& procedure) noexcept -> bool
	{
		if (const auto* rule = std::get_if<RuleSpecialProcedure>(&procedure))
		{
			return rule->once_per_turn;
		}

		if (const auto* xyz = std::get_if<XyzProcedure>(&procedure))
		{
			const auto* overlay = std::get_if<XyzProcedure::Overlay>(&xyz->method);
			return overlay && overlay->once_per_turn;
		}

		return false;
	}

	class SummonProcedureList : public std::vector<SummonProcedure>
	{
	public:
		using vector::vector;
	};
}
