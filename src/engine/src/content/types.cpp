#include <cg/content/types.hpp>

#include <algorithm>
#include <ranges>

#include <cg/domain/card.hpp>
#include <cg/domain/effect.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/summon.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/reason.hpp>
#include <cg/domain/event.hpp>

#include <cg/dsl/archetype.hpp>
#include <cg/dsl/state.hpp>

namespace cg::content
{
	auto TypeRegistry::generate_id() const noexcept -> dsl::TypeId
	{
		return dsl::TypeId{static_cast<dsl::TypeId::value_type>(definitions_.size())};
	}

	auto TypeRegistry::do_register(
		const std::string_view name,
		const dsl::ValueClass value_class,
		const dsl::TypeDefinition::SymbolResolver symbol_resolver
	) noexcept -> void
	{
		const auto id = generate_id();
		definitions_.emplace_back(id, name, value_class, symbol_resolver);
	}

	auto TypeRegistry::do_register_all() noexcept -> void
	{
		// ====================
		// 基础类别 -- 全小写,不解析
		// ====================

		do_register("void", dsl::ValueClass::VOID, none_symbol_resolver);
		do_register("bool", dsl::ValueClass::BOOL, none_symbol_resolver);
		do_register("int", dsl::ValueClass::INT, none_symbol_resolver);
		do_register("card", dsl::ValueClass::CARD, none_symbol_resolver);
		do_register("group", dsl::ValueClass::GROUP, none_symbol_resolver);

		// ====================
		// 开放名域
		// ====================

		// 开放名域只生成稳定的符号值,声明与使用位置由整卡校验检查

		// 系列/字段
		do_register(
			"archetype",
			dsl::ValueClass::SYMBOL,
			{
					.symbol = [](const std::string_view name) noexcept -> std::optional<symbol_underlying_type>
					{
						return dsl::ArchetypeId::of(name).raw();
					},
					.symbol_name = nullptr,
			}
		);
		// 脚本私有状态的键
		do_register(
			"state_key",
			dsl::ValueClass::SYMBOL,
			{
					.symbol = [](const std::string_view name) noexcept -> std::optional<symbol_underlying_type>
					{
						return dsl::StateKey::of(name).raw();
					},
					.symbol_name = nullptr,
			}
		);

		// ====================
		// 枚举值
		// ====================

		// domain/player.hpp
		do_register("player", dsl::ValueClass::ENUM, make_resolver<domain::PlayerSelector>());
		do_register("players", dsl::ValueClass::ENUM_SET, make_resolver<domain::PlayerSelector>());
		// domain/card.hpp
		do_register("card_type", dsl::ValueClass::ENUM, make_resolver<domain::CardType>());
		do_register("card_subtype", dsl::ValueClass::ENUM, make_resolver<domain::CardSubtype>());
		do_register("attribute", dsl::ValueClass::ENUM, make_resolver<domain::Attribute>());
		do_register("race", dsl::ValueClass::ENUM, make_resolver<domain::Race>());
		do_register("link_marker", dsl::ValueClass::ENUM, make_resolver<domain::LinkMarker>());
		do_register("base_numeric_property", dsl::ValueClass::ENUM, make_resolver<domain::BaseNumericProperty>());
		do_register("numeric_property", dsl::ValueClass::ENUM, make_resolver<domain::NumericProperty>());
		// domain/field.hpp
		do_register("position", dsl::ValueClass::ENUM, make_resolver<domain::Position>());
		do_register("positions", dsl::ValueClass::ENUM_SET, make_resolver<domain::Position>());
		do_register("zone", dsl::ValueClass::ENUM, make_resolver<domain::Zone>());
		do_register("zones", dsl::ValueClass::ENUM_SET, make_resolver<domain::Zone>());
		// domain/summon.hpp
		do_register("summon_method", dsl::ValueClass::ENUM, make_resolver<domain::SummonMethod>());
		// domain/phase.hpp
		do_register("phase", dsl::ValueClass::ENUM, make_resolver<domain::Phase>());
		do_register("battle_step", dsl::ValueClass::ENUM, make_resolver<domain::BattleStep>());
		do_register("damage_step", dsl::ValueClass::ENUM, make_resolver<domain::DamageStep>());
		// domain/reason.hpp
		do_register("reason", dsl::ValueClass::ENUM, make_resolver<domain::Reason>());
		// domain/effect.hpp
		do_register("protection", dsl::ValueClass::ENUM, make_resolver<domain::Protection>());
		// domain/event.hpp
		do_register("event_code", dsl::ValueClass::ENUM, make_resolver<domain::EventCode>());

		// dsl/state.hpp
		do_register("state_lifetime", dsl::ValueClass::ENUM, make_resolver<dsl::StateLifetime>());
	}

	TypeRegistry::TypeRegistry() noexcept
	{
		do_register_all();
	}

	auto TypeRegistry::contains(const dsl::TypeId id) const noexcept -> bool
	{
		return std::ranges::contains(definitions_, id, &dsl::TypeDefinition::id);
	}

	auto TypeRegistry::contains(const std::string_view name) const noexcept -> bool
	{
		return std::ranges::contains(definitions_, name, &dsl::TypeDefinition::name);
	}

	auto TypeRegistry::find(const dsl::TypeId id) const noexcept -> const dsl::TypeDefinition*
	{
		const auto it = std::ranges::find(definitions_, id, &dsl::TypeDefinition::id);
		if (it == definitions_.end())
		{
			return nullptr;
		}

		return &*it;
	}

	auto TypeRegistry::find(const std::string_view name) const noexcept -> const dsl::TypeDefinition*
	{
		const auto it = std::ranges::find(definitions_, name, &dsl::TypeDefinition::name);
		if (it == definitions_.end())
		{
			return nullptr;
		}

		return &*it;
	}
}
