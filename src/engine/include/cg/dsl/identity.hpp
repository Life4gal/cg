#pragma once

#include <optional>
#include <vector>

#include <cg/utility/enum.hpp>
#include <cg/utility/variant.hpp>

#include <cg/domain/card.hpp>

#include <cg/dsl/archetype.hpp>

namespace cg::dsl
{
	// 卡牌定义
	class CardIdentity
	{
	public:
		// 印刷数值未知(印刷值为`?`)
		class Unknown
		{
		public:
			[[nodiscard]] constexpr auto operator==(const Unknown&) const -> bool = default;
		};

		// 印刷值
		template<typename T>
		class PrintedValue : public std::variant<T, Unknown>
		{
		public:
			using std::variant<T, Unknown>::variant;
		};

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

			class LeveledMonster
			{
			public:
				domain::LevelRank level;
				PrintedValue<domain::AttackDefense> defense;
				std::optional<PendulumScale> pendulum_scale;

				[[nodiscard]] constexpr auto operator==(const LeveledMonster&) const -> bool = default;
			};

			class XyzMonster
			{
			public:
				domain::LevelRank rank;
				PrintedValue<domain::AttackDefense> defense;
				std::optional<PendulumScale> pendulum_scale;

				[[nodiscard]] constexpr auto operator==(const XyzMonster&) const -> bool = default;
			};

			class LinkMonster
			{
			public:
				utility::EnumMask<domain::LinkMarker> link_markers;

				[[nodiscard]] constexpr auto operator==(const LinkMonster&) const -> bool = default;
			};

			class Character : public std::variant<
						LeveledMonster,
						XyzMonster,
						LinkMonster
					>
			{
			public:
				using variant::variant;
			};

			domain::Attribute attribute;
			domain::Race race;
			PrintedValue<domain::AttackDefense> attack;

			// 印刷的无条件素材限制,与效果是否无效无关
			bool cannot_be_link_material;

			Character character;

			template<typename T>
				requires(utility::variant_index_v<T, Character> != utility::invalid_variant_index)
			[[nodiscard]] constexpr auto is() const noexcept -> bool
			{
				return std::holds_alternative<T>(character);
			}

			template<typename T>
				requires(utility::variant_index_v<T, Character> != utility::invalid_variant_index)
			[[nodiscard]] constexpr auto as() const noexcept -> const T*
			{
				return std::get_if<T>(&character);
			}

			[[nodiscard]] constexpr auto leveled() const noexcept -> const LeveledMonster*
			{
				return as<LeveledMonster>();
			}

			[[nodiscard]] constexpr auto xyz() const noexcept -> const XyzMonster*
			{
				return as<XyzMonster>();
			}

			[[nodiscard]] constexpr auto link() const noexcept -> const LinkMonster*
			{
				return as<LinkMonster>();
			}

			[[nodiscard]] constexpr auto level_rank() const noexcept -> const domain::LevelRank*
			{
				if (const auto* value = leveled())
				{
					return &value->level;
				}

				if (const auto* value = xyz())
				{
					return &value->rank;
				}

				return nullptr;
			}

			[[nodiscard]] constexpr auto defense() const noexcept -> const PrintedValue<domain::AttackDefense>*
			{
				if (const auto* value = leveled())
				{
					return &value->defense;
				}

				if (const auto* value = xyz())
				{
					return &value->defense;
				}

				return nullptr;
			}

			[[nodiscard]] constexpr auto pendulum_scale() const noexcept -> const PendulumScale*
			{
				if (const auto* value = leveled())
				{
					return value->pendulum_scale ? &*value->pendulum_scale : nullptr;
				}

				if (const auto* value = xyz())
				{
					return value->pendulum_scale ? &*value->pendulum_scale : nullptr;
				}

				return nullptr;
			}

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

		using archetypes_type = std::vector<ArchetypeId>;
		using code_list_type = std::vector<domain::CardCode>;

		static_assert(utility::variant_index_v<Monster, Kind> == std::to_underlying(domain::CardType::MONSTER));
		static_assert(utility::variant_index_v<Spell, Kind> == std::to_underlying(domain::CardType::SPELL));
		static_assert(utility::variant_index_v<Trap, Kind> == std::to_underlying(domain::CardType::TRAP));

		// 卡密
		// 目前的设计是卡牌脚本文件名即卡密,这意味着解析脚本内容时我们不知道卡牌的卡密,这个值必须由外部设置
		domain::CardCode code;

		// 卡类型
		Kind kind;
		// 子类型
		utility::EnumMask<domain::CardSubtype> subtypes;

		// 系列/字段
		archetypes_type archetypes;
		// 追加卡密
		code_list_type code_list;

		constexpr CardIdentity(
			const domain::CardCode code,
			const Kind& kind,
			const utility::EnumMask<domain::CardSubtype> subtypes = {},
			archetypes_type archetypes = {},
			code_list_type code_list = {}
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
