#include <cg/protocol/read.hpp>

#include <algorithm>

namespace cg::protocol
{
	namespace
	{
		[[nodiscard]] auto action_name(const flow::CatalogAction action) noexcept(false) -> std::string_view
		{
			const auto entry = std::ranges::find(actions, action, &ActionName::action);
			require(entry != actions.end());
			return entry->name;
		}

		[[nodiscard]] auto request_fields(const Input& input) noexcept(false) -> nlohmann::json
		{
			if (const auto* bind = std::get_if<Bind>(&input))
			{
				require(!bind->ticket.empty() && bind->ticket.size() <= max_ticket_bytes);
				return
				{
						{"type", "bind"},
						{"session", std::to_string(bind->session)},
						{"ticket", bind->ticket}
				};
			}
			if (const auto* ack = std::get_if<Acknowledge>(&input))
			{
				return
				{
						{"type", "ack"},
						{"seq", std::to_string(ack->sequence)}
				};
			}

			const auto& request = std::get<Request>(input);
			const auto id = std::to_string(request.id);
			if (const auto* expand = std::get_if<Expand>(&request.payload))
			{
				return
				{
						{"type", "expand"},
						{"request_id", id},
						{"action", action_name(expand->action)}
				};
			}
			if (const auto* start = std::get_if<Start>(&request.payload))
			{
				require(magic_enum::enum_contains(start->catalog.action));

				nlohmann::json message
				{
						{"type", "start"},
						{"request_id", id},
						{"catalog", start->catalog}
				};
				if (const auto* summon = std::get_if<flow::PlayerActionView::Summon>(&start->input))
				{
					require(flow::is_normal_summon(start->catalog.action) && summon->valid_locations());
					message["summon"] = *summon;
				}
				else
				{
					const auto index = std::get<index_type>(start->input);
					require(!flow::is_normal_summon(start->catalog.action) && std::in_range<std::uint32_t>(index));
					message["index"] = index;
				}

				return message;
			}

			const auto& reply = std::get<Reply>(request.payload);
			require(reply.indices.size() <= max_message_bytes / 2);
			require(std::ranges::all_of(reply.indices, std::in_range<std::uint32_t, index_type>));

			return
			{
					{"type", "reply"},
					{"request_id", id},
					{"decision", reply.decision},
					{"indices", reply.indices}
			};
		}

		[[nodiscard]] auto read_update(const nlohmann::json& value, const Update::Kind kind) noexcept(false) -> Update
		{
			const auto session = identifier(value.at("session"));
			service::PlayerUpdate current
			{
					.status = named<flow::SessionStatus>(value.at("status")),
					.view = read_view(value.at("view")),
					.pending = {},
					.actions = std::nullopt
			};
			const auto& pending = value.at("pending");

			if (value.contains("pending_error"))
			{
				require(value.size() == 9 && pending.is_null());

				current.pending = std::unexpected{named<domain::RejectReason>(value.at("pending_error"))};
			}
			else
			{
				require(value.size() == 8);

				if (!pending.is_null())
				{
					auto decision = read_decision(pending);
					require(decision.id.session == session && decision.player == current.view.viewer);
					current.pending->emplace(std::move(decision));
				}
			}

			const auto& context = value.at("actions");
			if (current.status == flow::SessionStatus::IDLE && current.view.viewer == current.view.turn_player)
			{
				require(!current.view.outcome && current.pending && !*current.pending);
				current.actions = read_actions(context, session, current.view);
			}
			else
			{
				require(context.is_null());
			}

			return
			{
					.kind = kind,
					.session = session,
					.message = {.sequence = identifier(value.at("seq")), .update = std::move(current)}
			};
		}

		[[nodiscard]] auto rejection(const nlohmann::json& reason) noexcept(false) -> service::PlayerError
		{
			if (reason == "disconnected")
			{
				return service::Disconnected{};
			}

			const auto& text = reason.get_ref<const nlohmann::json::string_t&>();
			for (const auto error: magic_enum::enum_values<service::DeliveryError>())
			{
				if (name(error) == text)
				{
					return error;
				}
			}

			return named<domain::RejectReason>(reason);
		}
	}

	auto encode(const Input& input) noexcept -> std::expected<std::string, std::string_view>
	{
		try
		{
			auto message = request_fields(input);
			message["version"] = version;
			auto text = message.dump();
			require(text.size() <= max_message_bytes);
			return text;
		}
		catch (const InvalidMessage&)
		{
			return std::unexpected{"invalid_message"};
		}
		catch (const nlohmann::json::exception&)
		{
			return std::unexpected{"invalid_message"};
		}
	}

	auto decode_output(const std::string_view text) noexcept -> std::expected<Output, std::string_view>
	{
		try
		{
			const auto message = parse<6, 9>(text);
			if (!message.at("version").is_number_unsigned() || message.at("version") != version)
			{
				return std::unexpected{"unsupported_version"};
			}

			const auto& type = message.at("type").get_ref<const nlohmann::json::string_t&>();
			if (type == "bound")
			{
				require(message.size() == 6);
				Bound seat
				{
						.session = identifier(message.at("session")),
						.player = named<domain::Player>(message.at("player")),
						.acknowledged = identifier(message.at("acknowledged")),
						.sequence = identifier(message.at("seq")),
				};
				require(seat.acknowledged <= seat.sequence);
				return seat;
			}

			if (type == "update" || type == "sync")
			{
				return read_update(message, type == "update" ? Update::Kind::UPDATE : Update::Kind::SYNC);
			}

			if (type == "options")
			{
				require(message.size() == 4);
				Options choices{.request = identifier(message.at("request_id")), .view = std::nullopt};
				if (const auto& view = message.at("options"); !view.is_null())
				{
					choices.view = read_options(view);
				}
				return choices;
			}

			if (type == "result")
			{
				Result response{.request = identifier(message.at("request_id")), .outcome = {}};
				if (message.at("accepted").get<bool>())
				{
					require(message.size() == 4);
				}
				else
				{
					require(message.size() == 5);
					response.outcome = std::unexpected{rejection(message.at("reason"))};
				}

				return response;
			}

			if (type == "error")
			{
				require(message.size() == 3);
				return Error{message.at("reason").get<std::string>()};
			}

			if (type == "closed")
			{
				require(message.size() == 2);
				return Closed{};
			}

			return std::unexpected{"unknown_message"};
		}
		catch (const InvalidMessage&)
		{
			return std::unexpected{"invalid_message"};
		}
		catch (const nlohmann::json::exception&)
		{
			return std::unexpected{"invalid_message"};
		}
	}
}
