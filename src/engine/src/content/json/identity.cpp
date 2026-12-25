#include <cg/content/card_reader_json.hpp>

#include <format>
#include <limits>
#include <ranges>

#include <cg/dsl/archetype.hpp>
#include <cg/content/types.hpp>
#include <cg/content/json/keys.hpp>

namespace cg::content
{
	auto CardReaderJson::read_identity(domain::CardCode code, const nlohmann::json::const_iterator& identity, const std::string_view path) noexcept -> std::optional<dsl::CardIdentity>
	{
		if (!identity.value().is_object())
		{
			fail(path, "identity must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(identity.value(), {"monster", "spell", "trap", "archetypes", "code_list"}))
		{
			fail(path, "identity has unknown field");
			return std::nullopt;
		}

		const auto monster_it = identity.value().find("monster");
		const auto spell_it = identity.value().find("spell");
		const auto trap_it = identity.value().find("trap");

		// 三种卡有且只有一种数据块
		if (
			const auto present =
					static_cast<int>(monster_it != identity.value().end()) +
					static_cast<int>(spell_it != identity.value().end()) +
					static_cast<int>(trap_it != identity.value().end());
			present != 1
		)
		{
			fail(std::format("{}.monster/spell/trap", path), "requires exactly one of `monster` / `spell` / `trap`");
			return std::nullopt;
		}

		// 子类型在各自的种类块内声明(monster/spell/trap.tags)
		utility::EnumMask<domain::CardSubtype> subtypes;

		dsl::CardIdentity::Kind kind{};
		if (monster_it != identity.value().end())
		{
			auto monster = read_identity_monster(monster_it, path, subtypes);
			if (!monster.has_value())
			{
				return std::nullopt;
			}

			kind = *monster;
		}
		else if (spell_it != identity.value().end())
		{
			auto spell = read_identity_spell(spell_it, path, subtypes);
			if (!spell.has_value())
			{
				return std::nullopt;
			}

			kind = *spell;
		}
		else if (trap_it != identity.value().end())
		{
			auto trap = read_identity_trap(trap_it, path, subtypes);
			if (!trap.has_value())
			{
				return std::nullopt;
			}

			kind = *trap;
		}
		else
		{
			std::unreachable();
		}

		std::vector<dsl::ArchetypeId> archetypes;
		if (const auto it = identity.value().find("archetypes");
			it != identity.value().end())
		{
			auto result = read_identity_archetypes(it, path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			archetypes = *std::move(result);
		}

		std::vector<domain::CardCode> code_list;
		if (const auto it = identity.value().find("code_list");
			it != identity.value().end())
		{
			auto result = read_identity_code_list(it, path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			code_list = *std::move(result);
		}

		return dsl::CardIdentity
		{
				code,
				kind,
				subtypes,
				std::move(archetypes),
				std::move(code_list),
		};
	}

	auto CardReaderJson::read_identity_monster(
		const nlohmann::json::const_iterator& monster,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Monster>
	{
		auto monster_path = std::format("{}.monster", path);

		auto tags_path = std::format("{}.tags", monster_path);
		auto attribute_path = std::format("{}.attribute", monster_path);
		auto race_path = std::format("{}.race", monster_path);
		auto level_path = std::format("{}.level", monster_path);
		auto attack_path = std::format("{}.attack", monster_path);
		auto defense_path = std::format("{}.defense", monster_path);
		auto link_marker_path = std::format("{}.link_marker", monster_path);
		auto cannot_be_link_material_path = std::format("{}.cannot_be_link_material", monster_path);

		if (!monster.value().is_object())
		{
			fail(std::move(monster_path), "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(monster.value(), {"tags", "attribute", "race", "level", "attack", "defense", "pendulum", "link_marker", "cannot_be_link_material"}))
		{
			fail(std::move(monster_path), "invalid monster block");
			return std::nullopt;
		}

		if (const auto it = monster.value().find("tags");
			it != monster.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		const auto attribute_it = monster.value().find("attribute");
		if (attribute_it == monster.value().end() || !attribute_it.value().is_string())
		{
			fail(std::move(attribute_path), "must be a string");
			return std::nullopt;
		}
		const auto& attribute_text = attribute_it.value().get_ref<const nlohmann::json::string_t&>();
		const auto attribute = utility::from_string<domain::Attribute>(attribute_text);
		if (!attribute.has_value())
		{
			fail(std::move(attribute_path), "unknown attribute");
			return std::nullopt;
		}

		const auto race_it = monster.value().find("race");
		if (race_it == monster.value().end() || !race_it.value().is_string())
		{
			fail(std::move(race_path), "must be a string");
			return std::nullopt;
		}
		const auto& race_text = race_it.value().get_ref<const nlohmann::json::string_t&>();
		const auto race = utility::from_string<domain::Race>(race_text);
		if (!race.has_value())
		{
			fail(std::move(race_path), "unknown race");
			return std::nullopt;
		}

		const auto read_printed = [&]<typename T>(const char* key, const std::string& location, dsl::CardIdentity::PrintedValue<T>& result) noexcept -> bool
		{
			const auto it = monster.value().find(key);
			if (it != monster.value().end() && *it == "?")
			{
				result = dsl::CardIdentity::Unknown{};
				return true;
			}

			if (it == monster.value().end() || !it.value().is_number_unsigned())
			{
				fail(location, "expected an unsigned integer or '?'");
				return false;
			}

			const auto value = it.value().get<std::uint64_t>();
			if (value > std::numeric_limits<std::underlying_type_t<T>>::max())
			{
				fail(location, std::format("must not exceed {}", std::numeric_limits<std::underlying_type_t<T>>::max()));
				return false;
			}

			result = static_cast<T>(value);
			return true;
		};

		dsl::CardIdentity::PrintedValue<domain::AttackDefense> attack;
		if (!read_printed("attack", attack_path, attack))
		{
			return std::nullopt;
		}

		std::optional<dsl::CardIdentity::Monster::PendulumScale> pendulum_scale;
		if (const auto it = monster.value().find("pendulum");
			it != monster.value().end())
		{
			pendulum_scale = read_identity_monster_pendulum(it, monster_path);
			if (!pendulum_scale.has_value())
			{
				return std::nullopt;
			}
		}

		dsl::CardIdentity::Monster::Character character;
		if (const auto it = monster.value().find("link_marker");
			it != monster.value().end())
		{
			if (pendulum_scale.has_value())
			{
				fail(monster_path, "pendulum and link are mutually exclusive");
				return std::nullopt;
			}

			if (monster.value().contains("level") || monster.value().contains("defense"))
			{
				fail(monster_path, "link monsters have neither level nor defense");
				return std::nullopt;
			}

			const auto link_marker = read_identity_monster_link_marker(it, link_marker_path);
			if (!link_marker.has_value())
			{
				return std::nullopt;
			}

			character = dsl::CardIdentity::Monster::LinkMonster{.link_markers = *link_marker};
		}
		else
		{
			const auto level_it = monster.value().find("level");
			if (level_it == monster.value().end() || !level_it.value().is_number_unsigned())
			{
				fail(std::move(level_path), "must be an unsigned integer");
				return std::nullopt;
			}

			const auto level_value = level_it.value().get<std::uint64_t>();
			if (level_value > 13)
			{
				fail(std::move(level_path), "cannot exceed 13");
				return std::nullopt;
			}

			dsl::CardIdentity::PrintedValue<domain::AttackDefense> defense;
			if (!read_printed("defense", defense_path, defense))
			{
				return std::nullopt;
			}

			const auto level = static_cast<domain::LevelRank>(level_value);
			if (out_subtypes.contains(domain::CardSubtype::XYZ))
			{
				character = dsl::CardIdentity::Monster::XyzMonster
				{
						.rank = level,
						.defense = defense,
						.pendulum_scale = pendulum_scale
				};
			}
			else
			{
				character = dsl::CardIdentity::Monster::LeveledMonster
				{
						.level = level,
						.defense = defense,
						.pendulum_scale = pendulum_scale
				};
			}
		}

		bool cannot_be_link_material = false;
		if (const auto it = monster.value().find("cannot_be_link_material");
			it != monster.value().end())
		{
			if (!it.value().is_boolean())
			{
				fail(std::move(cannot_be_link_material_path), "expected a boolean");
				return std::nullopt;
			}

			cannot_be_link_material = it.value().get<bool>();
		}

		return dsl::CardIdentity::Monster
		{
				.attribute = *attribute,
				.race = *race,
				.attack = attack,
				.cannot_be_link_material = cannot_be_link_material,
				.character = character,
		};
	}

	auto CardReaderJson::read_identity_monster_pendulum(
		const nlohmann::json::const_iterator& pendulum,
		const std::string_view path
	) noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>
	{
		auto pendulum_path = std::format("{}.pendulum", path);

		if (!pendulum.value().is_object())
		{
			fail(std::move(pendulum_path), "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(pendulum.value(), {"left", "right"}))
		{
			fail(std::move(pendulum_path), "pendulum allows only `left` / `right`");
			return std::nullopt;
		}

		const auto left_it = pendulum.value().find("left");
		if (left_it == pendulum.value().end() || !left_it.value().is_number_unsigned())
		{
			fail(std::move(pendulum_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto left = left_it.value().get<nlohmann::json::number_unsigned_t>();
		if (left > 13)
		{
			fail(std::move(pendulum_path), "scale out of range 0...13");
			return std::nullopt;
		}

		const auto right_it = pendulum.value().find("right");
		if (right_it == pendulum.value().end() || !right_it.value().is_number_unsigned())
		{
			fail(std::move(pendulum_path), "must be a unsigned integer");
			return std::nullopt;
		}
		const auto right = right_it.value().get<nlohmann::json::number_unsigned_t>();
		if (right > 13)
		{
			fail(std::move(pendulum_path), "scale out of range 0...13");
			return std::nullopt;
		}

		return dsl::CardIdentity::Monster::PendulumScale
		{
				.left = static_cast<domain::PendulumScale>(static_cast<std::underlying_type_t<domain::PendulumScale>>(left)),
				.right = static_cast<domain::PendulumScale>(static_cast<std::underlying_type_t<domain::PendulumScale>>(right)),
		};
	}

	auto CardReaderJson::read_identity_monster_link_marker(
		const nlohmann::json::const_iterator& link_marker,
		const std::string_view path
	) noexcept -> std::optional<utility::EnumMask<domain::LinkMarker>>
	{
		if (!link_marker.value().is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		utility::EnumMask<domain::LinkMarker> markers{};
		for (const auto [index, item]: link_marker.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", path, index);

			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto marker = utility::from_string<domain::LinkMarker>(text);
			if (!marker.has_value())
			{
				fail(std::move(item_path), std::format("unknown link marker `{}`", text));
				return std::nullopt;
			}
			if (markers.contains(*marker))
			{
				fail(std::move(item_path), "duplicate link marker");
				return std::nullopt;
			}

			markers.add_with(*marker);
		}

		return markers;
	}

	auto CardReaderJson::read_identity_spell(
		const nlohmann::json::const_iterator& spell,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Spell>
	{
		auto spell_path = std::format("{}.spell", path);

		const auto tags_path = std::format("{}.tags", spell_path);

		if (!spell.value().is_object())
		{
			fail(std::move(spell_path), "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(spell.value(), {"tags"}))
		{
			fail(std::move(spell_path), "has unknown field");
			return std::nullopt;
		}

		if (const auto it = spell.value().find("tags");
			it != spell.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		return dsl::CardIdentity::Spell{};
	}

	auto CardReaderJson::read_identity_trap(
		const nlohmann::json::const_iterator& trap,
		const std::string_view path,
		utility::EnumMask<domain::CardSubtype>& out_subtypes
	) noexcept -> std::optional<dsl::CardIdentity::Trap>
	{
		auto trap_path = std::format("{}.trap", path);

		const auto tags_path = std::format("{}.tags", trap_path);

		if (!trap.value().is_object())
		{
			fail(std::move(trap_path), "must be an object");
			return std::nullopt;
		}

		if (!json::only_specified_keys(trap.value(), {"tags"}))
		{
			fail(std::move(trap_path), "has unknown field");
			return std::nullopt;
		}

		if (const auto it = trap.value().find("tags");
			it != trap.value().end())
		{
			const auto result = read_identity_subtypes(it, tags_path);
			if (!result.has_value())
			{
				return std::nullopt;
			}

			out_subtypes = *result;
		}

		return dsl::CardIdentity::Trap{};
	}

	auto CardReaderJson::read_identity_subtypes(
		const nlohmann::json::const_iterator& subtypes,
		const std::string_view path
	) noexcept -> std::optional<utility::EnumMask<domain::CardSubtype>>
	{
		if (!subtypes.value().is_array())
		{
			fail(path, "must be an array");
			return std::nullopt;
		}

		utility::EnumMask<domain::CardSubtype> result{};
		for (const auto [index, item]: subtypes.value() | std::views::enumerate)
		{
			auto subtype_item_path = std::format("{}[{}]", path, index);

			if (!item.is_string())
			{
				fail(std::move(subtype_item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto subtype = utility::from_string<domain::CardSubtype>(text);
			if (!subtype.has_value())
			{
				fail(std::move(subtype_item_path), std::format("unknown subtype `{}`", text));
				return std::nullopt;
			}

			result.add_with(*subtype);
		}

		return result;
	}

	auto CardReaderJson::read_identity_archetypes(
		const nlohmann::json::const_iterator& archetypes,
		const std::string_view path
	) noexcept -> std::optional<std::vector<dsl::ArchetypeId>>
	{
		auto archetypes_path = std::format("{}.archetypes", path);

		if (!archetypes.value().is_array())
		{
			fail(std::move(archetypes_path), "must be an array");
			return std::nullopt;
		}

		std::vector<dsl::ArchetypeId> as{};
		as.reserve(archetypes.value().size());

		for (const auto [index, item]: archetypes.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", archetypes_path, index);

			if (!item.is_string())
			{
				fail(std::move(item_path), "must be a string");
				return std::nullopt;
			}

			const auto& text = item.get_ref<const nlohmann::json::string_t&>();
			const auto archetype = dsl::ArchetypeId::of(text);

			as.push_back(archetype);
		}

		return as;
	}

	auto CardReaderJson::read_identity_code_list(
		const nlohmann::json::const_iterator& code_list,
		const std::string_view path
	) noexcept -> std::optional<std::vector<domain::CardCode>>
	{
		auto code_list_path = std::format("{}.code_list", path);

		if (!code_list.value().is_array())
		{
			fail(std::move(code_list_path), "must be an array");
			return std::nullopt;
		}

		std::vector<domain::CardCode> cl{};
		cl.reserve(code_list.value().size());

		for (const auto [index, item]: code_list.value() | std::views::enumerate)
		{
			auto item_path = std::format("{}[{}]", code_list_path, index);

			if (!item.is_number_unsigned())
			{
				fail(std::move(item_path), "must be an integer");
				return std::nullopt;
			}

			const auto code = item.get<nlohmann::json::number_unsigned_t>();
			if (code > std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max())
			{
				fail(std::move(item_path), std::format("must less than {}", std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max()));
				return std::nullopt;
			}

			cl.push_back(static_cast<domain::CardCode>(static_cast<std::underlying_type_t<domain::CardCode>>(code)));
		}

		return cl;
	}
}
