#include <iostream>
#include <map>
#include <ranges>
#include <stdexcept>
#include <thread>

#include <cg/content/environment.hpp>
#include <cg/network/server.hpp>

#include <nlohmann/json.hpp>

namespace
{
	using namespace cg;

	using card_code_type = std::underlying_type_t<domain::CardCode>;
	using session_type = network::Server::session_type;
	using duration_type = network::ServerConfig::duration_type;
	using tickets_type = network::Server::tickets_type;
	using card_sets_type = std::map<session_type, content::CardSet>;

	template<typename T>
	[[nodiscard]] auto unsigned_number(const nlohmann::json& value) noexcept(false) -> T
	{
		const auto number = value.get_ref<const nlohmann::json::number_unsigned_t&>();
		if (!std::in_range<T>(number))
		{
			throw std::invalid_argument{"invalid unsigned number"};
		}

		return static_cast<T>(number);
	}

	template<typename T>
	[[nodiscard]] auto setting(const nlohmann::json& settings, const std::string_view key, const T fallback) noexcept(false) -> T
	{
		const auto found = settings.find(key);
		return found == settings.end() ? fallback : unsigned_number<T>(*found);
	}

	// 本机启动配置由宿主通过标准输入提供,玩家连接仅接触自己的席位凭据
	[[nodiscard]] auto configure(const nlohmann::json& settings) noexcept(false) -> network::ServerConfig
	{
		network::ServerConfig config;
		config.port = setting(settings, "port", config.port);
		config.delivery.messages = setting(settings, "messages", config.delivery.messages);
		config.delivery_timeout = duration_type{setting(settings, "delivery_ms", config.delivery_timeout.count())};
		config.reconnect_timeout = duration_type{setting(settings, "reconnect_ms", config.reconnect_timeout.count())};
		config.finished_timeout = duration_type{setting(settings, "finished_ms", config.finished_timeout.count())};

		return config;
	}

	[[nodiscard]] auto read_decks(const nlohmann::json& value) noexcept(false) -> flow::DuelConfig::decks_type
	{
		flow::DuelConfig::decks_type decks;
		const auto& inputs = value.get_ref<const nlohmann::json::array_t&>();
		if (inputs.size() != decks.size())
		{
			throw std::invalid_argument{"invalid deck count"};
		}

		for (auto&& [deck, input]: std::views::zip(decks, inputs))
		{
			const auto& codes = input.get_ref<const nlohmann::json::array_t&>();
			deck.reserve(codes.size());
			for (const auto& code: codes)
			{
				deck.push_back(domain::CardCode{unsigned_number<card_code_type>(code)});
			}
		}

		return decks;
	}

	[[nodiscard]] auto duel_config(const nlohmann::json& room) noexcept(false) -> flow::DuelConfig
	{
		flow::DuelConfig duel{};
		duel.seed = setting(room, "seed", duel.seed);
		duel.life_points = setting(room, "life_points", duel.life_points);
		duel.decks = read_decks(room.at("decks"));
		if (room.contains("extra_decks"))
		{
			duel.extra_decks = read_decks(room.at("extra_decks"));
		}

		return duel;
	}

	[[nodiscard]] auto register_rooms(network::Server& server, const content::CardLibrary& library, const nlohmann::json& rooms) noexcept(false) -> std::optional<card_sets_type>
	{
		if (!rooms.is_array())
		{
			return std::nullopt;
		}

		card_sets_type sets;
		for (const auto& room: rooms)
		{
			const auto session = unsigned_number<session_type>(room.at("session"));
			const auto& tickets = room.at("tickets");
			if (!tickets.is_array() || tickets.size() != std::tuple_size_v<tickets_type>)
			{
				return std::nullopt;
			}

			const auto duel = duel_config(room);
			auto codes = duel.decks[0];
			codes.append_range(duel.decks[1]);
			for (const auto& deck: duel.extra_decks)
			{
				codes.append_range(deck);
			}
			auto cards = library.build(codes);
			if (!cards.has_value())
			{
				for (const auto& error: cards.error())
				{
					std::cerr << error << '\n';
				}

				return std::nullopt;
			}

			if (!server.add_room(session, tickets.get<tickets_type>(), *cards, duel))
			{
				return std::nullopt;
			}

			sets.emplace(session, *std::move(cards));
		}

		return sets;
	}

	// 原房间关闭后用新局号复核权威输入,只向宿主报告结果
	auto replay(network::Server& server, const card_sets_type& sets) noexcept -> bool
	{
		session_type id = 0;
		for (const auto& [session, cards]: sets)
		{
			while (sets.contains(id))
			{
				id += 1;
			}

			const auto record = server.take_record(session);
			if (!record)
			{
				return false;
			}

			const auto result = flow::MatchReplay::run(id, cards, *record);
			id += 1;

			if (!result)
			{
				return false;
			}

			nlohmann::json summary
			{
					{"session", session},
					{"steps", record->steps.size()},
					{"errors", server.take_errors(session).size()}
			};
			if (const auto snapshot = (*result)->snapshot();
				snapshot && snapshot->outcome)
			{
				const auto winner = snapshot->outcome->winner;

				summary["winner"] = winner ? nlohmann::json(std::to_underlying(*winner)) : nlohmann::json(nullptr);
				summary["life_points"] = {snapshot->state.player_boards[0].life_points, snapshot->state.player_boards[1].life_points};
				summary["reason"] = std::to_underlying(snapshot->outcome->reason);
			}

			std::cout << summary.dump() << '\n';
		}

		return true;
	}
}

auto main() -> int //
try
{
	std::string line;
	std::getline(std::cin, line);
	const auto settings = nlohmann::json::parse(line);

	content::Environment environment;
	for (const auto& root: environment.library.roots())
	{
		environment.library.remove_root(root);
	}

	// 演练可组合测试夹具与正式卡库,按配置顺序查找同一卡密
	if (const auto roots = settings.find("cards"); roots != settings.end() && roots->is_array())
	{
		for (const auto& root: *roots)
		{
			environment.library.add_root(root.get<std::string>());
		}
	}
	else
	{
		environment.library.add_root(settings.value("cards", "cards"));
	}

	network::Server server{};
	if (!server.setup(configure(settings)))
	{
		return -1;
	}

	const auto sets = register_rooms(server, environment.library, settings.at("rooms"));
	if (!sets.has_value())
	{
		return -1;
	}

	network::Server::result_type result;
	std::jthread worker
	{
			[&server, &result](const std::stop_token token) noexcept -> void
			{
				result = server.run(token);
			}
	};
	std::cout << nlohmann::json{{"port", server.port()}}.dump() << '\n' << std::flush;
	while (std::getline(std::cin, line) && line != "stop") {}

	worker.request_stop();
	worker.join();
	return result && replay(server, *sets) ? 0 : -1;
}
catch (const nlohmann::json::exception&)
{
	return -1;
}
catch (const std::invalid_argument&)
{
	return -1;
}
