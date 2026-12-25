#pragma once

#include <set>

#include <cg/protocol/message.hpp>
#include <cg/protocol/fields.hpp>

namespace cg::protocol
{
	class InvalidMessage {};

	constexpr auto require(const bool valid) noexcept(false) -> void
	{
		if (!valid)
		{
			throw InvalidMessage{}; // NOLINT(hicpp-exception-baseclass)
		}
	}

	// 两个方向的消息深度不同,保留每层已出现的键,避免解析器覆盖重复字段
	template<std::size_t MaxDepth, std::size_t MaxFields>
	[[nodiscard]] auto parse(const std::string_view text) noexcept(false) -> nlohmann::json
	{
		require(text.size() <= max_message_bytes);
		std::array<std::set<std::string>, MaxDepth> keys;

		return nlohmann::json::parse(
			text,
			[&](const int depth, const nlohmann::json::parse_event_t event, const nlohmann::json& value) noexcept(false) -> bool
			{
				if (event == nlohmann::json::parse_event_t::object_start || event == nlohmann::json::parse_event_t::array_start)
				{
					require(std::cmp_less(depth, MaxDepth));
					keys[depth].clear();
				}
				if (event == nlohmann::json::parse_event_t::key)
				{
					auto& fields = keys[depth - 1];
					require(fields.size() < MaxFields && fields.emplace(value.get<std::string>()).second);
				}

				return true;
			}
		);
	}

	template<typename T>
	[[nodiscard]] auto number(const nlohmann::json& value) noexcept(false) -> T
	{
		if (value.is_number_unsigned())
		{
			const auto raw = value.get<nlohmann::json::number_unsigned_t>();
			require(std::in_range<T>(raw));
			return static_cast<T>(raw);
		}
		if constexpr (std::is_signed_v<T>)
		{
			require(value.is_number_integer());
			const auto raw = value.get<nlohmann::json::number_integer_t>();
			require(std::in_range<T>(raw));
			return static_cast<T>(raw);
		}

		throw InvalidMessage{}; // NOLINT(hicpp-exception-baseclass)
	}

	template<typename T>
	[[nodiscard]] auto named(const nlohmann::json& value) noexcept(false) -> T
	{
		const auto& text = value.get_ref<const std::string&>();
		for (const auto item: magic_enum::enum_values<T>())
		{
			if (name(item) == text)
			{
				return item;
			}
		}

		throw InvalidMessage{}; // NOLINT(hicpp-exception-baseclass)
	}

	template<typename Read>
	[[nodiscard]] auto array_of(const nlohmann::json& values, Read read) noexcept(false) -> std::vector<std::invoke_result_t<Read, const nlohmann::json&>>
	{
		require(values.is_array());
		std::vector<std::invoke_result_t<Read, const nlohmann::json&>> result;
		result.reserve(values.size());
		for (const auto& value: values)
		{
			result.push_back(read(value));
		}

		return result;
	}

	template<typename Read>
	[[nodiscard]] auto optional_field(const nlohmann::json& object, const char* key, Read read) noexcept(false) -> std::optional<std::invoke_result_t<Read, const nlohmann::json&>>
	{
		std::optional<std::invoke_result_t<Read, const nlohmann::json&>> result;
		if (const auto field = object.find(key);
			field != object.end())
		{
			result.emplace(read(*field));
		}

		return result;
	}

	[[nodiscard]] inline auto column_of(const nlohmann::json& value) noexcept(false) -> domain::FieldColumn
	{
		const auto index = number<std::uint8_t>(value);
		require(index < domain::total_field_columns);

		return domain::FieldColumn{index};
	}

	[[nodiscard]] inline auto code_of(const nlohmann::json& value) noexcept(false) -> domain::CardCode
	{
		return domain::CardCode{number<std::underlying_type_t<domain::CardCode>>(value)};
	}

	inline auto check_slot(
		const domain::Zone zone,
		const std::optional<domain::Player> player,
		const std::optional<domain::FieldColumn> column
	) noexcept(false) -> void
	{
		using enum domain::Zone;

		switch (zone)
		{
			case EXTRA_MONSTER:
			{
				require(!player && (column == domain::FieldColumn::EX1 || column == domain::FieldColumn::EX2));
				break;
			}
			case FIELD_SPELL:
			{
				require(player && !column);
				break;
			}
			case MONSTER:
			case SPELL_TRAP:
			{
				require(player && column);
				break;
			}
			case NOT_EXIST:
			case DECK:
			case EXTRA_DECK:
			case HAND:
			case GRAVEYARD:
			case BANISHED:
			case OVERLAY:
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				throw InvalidMessage{};
			}
		}
	}

	[[nodiscard]] auto read_markers(const nlohmann::json& value) noexcept(false) -> utility::EnumMask<domain::LinkMarker>;
	[[nodiscard]] auto read_view(const nlohmann::json& value) noexcept(false) -> flow::PlayerView;
	[[nodiscard]] auto read_actions(const nlohmann::json& value, session_type session, const flow::PlayerView& view) noexcept(false) -> flow::ActionContext;
	[[nodiscard]] auto read_action(const nlohmann::json& value) noexcept(false) -> flow::PlayerAction;
	[[nodiscard]] auto read_decision(const nlohmann::json& value, const flow::PlayerView& view) noexcept(false) -> flow::PlayerDecisionView;
	[[nodiscard]] auto identifier(const nlohmann::json& value) noexcept(false) -> identifier_type;
}
