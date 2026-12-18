#include <cg/network/protocol/fields.hpp>

#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <string_view>

namespace cg::network::protocol
{
	namespace
	{
		class InvalidMessage {};

		auto require(const bool valid) noexcept(false) -> void
		{
			if (!valid)
			{
				throw InvalidMessage{}; // NOLINT(hicpp-exception-baseclass)
			}
		}

		// v1最深为reply的下标数组或start的目录编号,拒绝重复字段和额外嵌套
		[[nodiscard]] auto parse(const std::string_view text) noexcept(false) -> nlohmann::json
		{
			require(text.size() <= max_message_bytes);
			std::array<std::set<std::string>, 2> keys;

			return nlohmann::json::parse(
				text,
				[&](const int depth, const nlohmann::json::parse_event_t event, const nlohmann::json& value) noexcept(false) -> bool
				{
					require(depth <= 2);

					if (event == nlohmann::json::parse_event_t::object_start || event == nlohmann::json::parse_event_t::array_start)
					{
						require(depth < 2);
						keys[depth].clear();
					}

					if (event == nlohmann::json::parse_event_t::key)
					{
						auto& fields = keys[depth - 1];
						require(fields.size() < 5 && fields.emplace(value.get<nlohmann::json::string_t>()).second);
					}

					return true;
				}
			);
		}

		[[nodiscard]] auto identifier(const nlohmann::json& value) noexcept(false) -> identifier_type
		{
			const auto& digits = value.get_ref<const nlohmann::json::string_t&>();
			require(!digits.empty() && (digits.size() == 1 || digits.front() != '0'));

			identifier_type result{};
			const auto end = digits.data() + digits.size();
			const auto parsed = std::from_chars(digits.data(), end, result);
			require(parsed.ec == std::errc{} && parsed.ptr == end);

			return result;
		}

		[[nodiscard]] auto index_of(const nlohmann::json& value) noexcept(false) -> connection_type::index_type
		{
			require(value.is_number_unsigned() && value <= std::numeric_limits<std::uint32_t>::max());

			return value.get<connection_type::index_type>();
		}

		[[nodiscard]] auto action_of(const nlohmann::json& value) noexcept(false) -> flow::CatalogAction
		{
			const auto found = std::ranges::find(
				actions,
				value.get_ref<const nlohmann::json::string_t&>(),
				&ActionName::name
			);
			require(found != actions.end());

			return found->action;
		}
	}

	auto decode(const std::string_view text) noexcept -> std::expected<Input, std::string_view>
	{
		try
		{
			const auto message = parse(text);

			if (!message.at("version").is_number_unsigned() || message.at("version") != version)
			{
				return std::unexpected{"unsupported_version"};
			}

			const auto& type = message.at("type");

			if (type == "bind")
			{
				const auto& ticket = message.at("ticket").get_ref<const Server::ticket_type&>();
				require(message.size() == 4 && !ticket.empty() && ticket.size() <= Server::max_ticket_bytes);

				return Bind{.session = identifier(message.at("session")), .ticket = ticket};
			}

			if (type == "ack")
			{
				require(message.size() == 3);

				return Acknowledge{identifier(message.at("seq"))};
			}

			const auto request = identifier(message.at("request_id"));
			if (type == "expand")
			{
				require(message.size() == 4);
				return Request{.id = request, .payload = Expand{action_of(message.at("action"))}};
			}

			if (type == "start")
			{
				const auto& catalog = message.at("catalog");
				require(message.size() == 5 && catalog.size() == 3);

				const flow::CatalogId id
				{
						.session = identifier(catalog.at("session")),
						.revision = identifier(catalog.at("revision")),
						.action = action_of(catalog.at("action")),
				};

				return Request{.id = request, .payload = Start{.catalog = id, .index = index_of(message.at("index"))}};
			}

			if (type == "reply")
			{
				const auto& decision = message.at("decision");
				const auto& indices = message.at("indices");
				require(message.size() == 5 && decision.size() == 2 && indices.is_array());

				Reply reply{.decision = {.session = identifier(decision.at("session")), .sequence = identifier(decision.at("sequence"))}, .indices = {}};
				reply.indices.reserve(indices.size());
				for (const auto& index: indices)
				{
					reply.indices.push_back(index_of(index));
				}

				return Request{.id = request, .payload = std::move(reply)};
			}
		}
		catch (const InvalidMessage&)
		{
			return std::unexpected{"invalid_message"};
		}
		catch (const nlohmann::json::exception&)
		{
			return std::unexpected{"invalid_message"};
		}

		return std::unexpected{"unknown_message"};
	}
}
