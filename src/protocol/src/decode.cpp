#include <cg/protocol/read.hpp>

#include <algorithm>
#include <charconv>
#include <limits>

namespace cg::protocol
{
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

	namespace
	{
		[[nodiscard]] auto index_of(const nlohmann::json& value) noexcept(false) -> index_type
		{
			require(value.is_number_unsigned() && value <= std::numeric_limits<std::uint32_t>::max());

			return value.get<index_type>();
		}
	}

	auto decode(const std::string_view text) noexcept -> std::expected<Input, std::string_view>
	{
		try
		{
			const auto message = parse<5, 6>(text);

			if (!message.at("version").is_number_unsigned() || message.at("version") != version)
			{
				return std::unexpected{"unsupported_version"};
			}

			const auto& type = message.at("type");

			if (type == "bind")
			{
				const auto& ticket = message.at("ticket").get_ref<const ticket_type&>();
				require(message.size() == 4 && !ticket.empty() && ticket.size() <= max_ticket_bytes);

				return Bind{.session = identifier(message.at("session")), .ticket = ticket};
			}

			if (type == "ack")
			{
				require(message.size() == 3);

				return Acknowledge{identifier(message.at("seq"))};
			}

			const auto request = identifier(message.at("request_id"));
			if (type == "start")
			{
				require(message.size() == 5);
				return Request
				{
						.id = request,
						.payload = Start
						{
								.id = message.at("action_id").get<flow::ActionId>(),
								.action = read_action(message.at("action")),
						}
				};
			}

			if (type == "reply")
			{
				const auto& indices = message.at("indices");
				require(message.size() == 5 && indices.is_array());

				Reply reply{.decision = message.at("decision").get<flow::DecisionId>(), .indices = {}};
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

namespace cg::flow
{
	auto from_json(const nlohmann::json& value, ActionId& id) noexcept(false) -> void
	{
		protocol::require(value.size() == 2);

		id =
		{
				.session = protocol::identifier(value.at("session")),
				.revision = protocol::identifier(value.at("revision")),
		};
	}

	auto from_json(const nlohmann::json& value, DecisionId& id) noexcept(false) -> void
	{
		protocol::require(value.size() == 2);
		id =
		{
				.session = protocol::identifier(value.at("session")),
				.sequence = protocol::identifier(value.at("sequence")),
		};
	}
}
