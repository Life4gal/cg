#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/utility/enum.hpp>

#include <cg/domain/card.hpp>

#include <cg/dsl/archetype.hpp>

namespace cg::dsl
{
	// 卡牌定义
	class CardIdentity
	{
	public:
		// 怪兽卡数据
		class Monster
		{
		public:
			class PendulumScale
			{
			public:
				domain::PendulumScale left;
				domain::PendulumScale right;

				[[nodiscard]] constexpr auto operator==(const PendulumScale&) const -> bool = default;
			};

			// 属性
			domain::Attribute attribute;
			// 种族
			domain::Race race;
			// 等级/阶级
			std::optional<domain::LevelRank> level;
			// 攻击力
			domain::AttackDefense attack;
			// 守备力
			std::optional<domain::AttackDefense> defense;

			// 灵摆刻度 -- 如果是怪兽卡且是灵摆怪兽
			std::optional<PendulumScale> pendulum_scale;
			// 连接箭头 -- 如果是怪兽卡且是连接怪兽
			std::optional<utility::EnumMask<domain::LinkMarker>> link_marker;
			// 印刷的无条件素材限制,与效果是否无效无关
			bool cannot_be_link_material;

			[[nodiscard]] constexpr auto operator==(const Monster&) const -> bool = default;
		};

		// 魔法卡数据
		class Spell
		{
		public:
			[[nodiscard]] constexpr auto operator==(const Spell&) const -> bool = default;
		};

		// 陷阱卡数据
		class Trap
		{
		public:
			[[nodiscard]] constexpr auto operator==(const Trap&) const -> bool = default;
		};

		class Kind : public std::variant<Monster, Spell, Trap>
		{
		public:
			using variant::variant;
		};

		// 卡密
		// 目前的设计是卡牌脚本文件名即卡密,这意味着解析脚本内容时我们不知道卡牌的卡密,这个值必须由外部设置
		domain::CardCode code;

		// 卡类型
		Kind kind;
		// 子类型
		utility::EnumMask<domain::CardSubtype> subtypes;

		// 系列/字段
		std::vector<ArchetypeId> archetypes;
		// 追加卡密
		std::vector<domain::CardCode> code_list;

		constexpr CardIdentity(
			const domain::CardCode code,
			const Kind& kind,
			const utility::EnumMask<domain::CardSubtype> subtypes = {},
			std::vector<ArchetypeId> archetypes = {},
			std::vector<domain::CardCode> code_list = {}
		) noexcept
			: code{code},
			  kind{kind},
			  subtypes{subtypes},
			  archetypes{std::move(archetypes)},
			  code_list{std::move(code_list)} {}

		constexpr CardIdentity(const CardIdentity&) noexcept = delete;
		constexpr auto operator=(const CardIdentity&) noexcept -> CardIdentity& = delete;
		constexpr CardIdentity(CardIdentity&&) noexcept = default;
		constexpr auto operator=(CardIdentity&&) noexcept -> CardIdentity& = default;

		constexpr ~CardIdentity() noexcept = default;

		[[nodiscard]] constexpr auto operator==(const CardIdentity&) const -> bool = default;
	};
}
