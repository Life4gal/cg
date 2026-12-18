#include <cg/network/protocol/fields.hpp>

namespace cg::network::protocol
{
	namespace
	{
		using protocol::name;

		[[nodiscard]] auto name(const domain::Phase value) noexcept -> std::string_view
		{
			switch (value)
			{
				case domain::Phase::DRAW:
				{
					return "draw";
				}
				case domain::Phase::STANDBY:
				{
					return "standby";
				}
				case domain::Phase::MAIN_1:
				{
					return "main_1";
				}
				case domain::Phase::BATTLE:
				{
					return "battle";
				}
				case domain::Phase::MAIN_2:
				{
					return "main_2";
				}
				case domain::Phase::END:
				{
					return "end";
				}
				default: // NOLINT(clang-diagnostic-covered-switch-default)
				{
					std::unreachable();
				}
			}
		}

		[[nodiscard]] auto name(const domain::WinReason value) noexcept -> std::string_view
		{
			switch (value)
			{
				case domain::WinReason::LIFE_POINTS:
				{
					return "life_points";
				}
				case domain::WinReason::DECK_OUT:
				{
					return "deck_out";
				}
				case domain::WinReason::EFFECT:
				{
					return "effect";
				}
				case domain::WinReason::SURRENDER:
				{
					return "surrender";
				}
				default: // NOLINT(clang-diagnostic-covered-switch-default)
				{
					std::unreachable();
				}
			}
		}

		[[nodiscard]] auto card(const flow::PlayerView::Card& value) noexcept -> nlohmann::json
		{
			nlohmann::json result
			{
					{"owner", name(value.owner)},
					{"controller", name(value.controller)}
			};

			if (value.code)
			{
				result["code"] = std::to_underlying(*value.code);
			}

			if (value.position)
			{
				result["position"] = name(*value.position);
			}

			return result;
		}
	}

	[[nodiscard]] auto name(const domain::Player player) noexcept -> std::string_view
	{
		switch (player)
		{
			case domain::Player::FIRST:
			{
				return "first";
			}
			case domain::Player::SECOND:
			{
				return "second";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	[[nodiscard]] auto name(const domain::Zone zone) noexcept -> std::string_view
	{
		switch (zone)
		{
			case domain::Zone::NOT_EXIST:
			{
				return "not_exist";
			}
			case domain::Zone::DECK:
			{
				return "deck";
			}
			case domain::Zone::EXTRA_DECK:
			{
				return "extra_deck";
			}
			case domain::Zone::HAND:
			{
				return "hand";
			}
			case domain::Zone::GRAVEYARD:
			{
				return "graveyard";
			}
			case domain::Zone::BANISHED:
			{
				return "banished";
			}
			case domain::Zone::MONSTER:
			{
				return "monster";
			}
			case domain::Zone::EXTRA_MONSTER:
			{
				return "extra_monster";
			}
			case domain::Zone::SPELL_TRAP:
			{
				return "spell_trap";
			}
			case domain::Zone::FIELD_SPELL:
			{
				return "field_spell";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	[[nodiscard]] auto name(const domain::Position position) noexcept -> std::string_view
	{
		switch (position)
		{
			case domain::Position::FACE_UP_ATTACK:
			{
				return "face_up_attack";
			}
			case domain::Position::FACE_UP_DEFENSE:
			{
				return "face_up_defense";
			}
			case domain::Position::FACE_DOWN_DEFENSE:
			{
				return "face_down_defense";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	auto encode(const flow::PlayerView& view) noexcept -> nlohmann::json
	{
		nlohmann::json result
		{
				{"viewer", name(view.viewer)},
				{"turn_id", std::to_underlying(view.turn_id)},
				{"turn_player", name(view.turn_player)},
				{"phase", name(view.phase)},
				{"life_points", view.life_points},
				{"outcome", nullptr},
				{"zones", nlohmann::json::array()},
				{"field", nlohmann::json::array()},
				{"disclosures", nlohmann::json::array()},
		};

		if (view.outcome)
		{
			const auto& [winner, reason] = *view.outcome;
			result["outcome"] =
			{
					{"winner", winner ? nlohmann::json(name(*winner)) : nlohmann::json(nullptr)},
					{"reason", name(reason)}
			};
		}

		for (const auto& zone: view.zones)
		{
			nlohmann::json entry
			{
					{"player", name(zone.player)},
					{"zone", name(zone.zone)},
					{"count", zone.count},
					{"cards", nlohmann::json::array()}
			};
			for (const auto& visible: zone.cards)
			{
				entry["cards"].push_back(card(visible));
			}

			result["zones"].push_back(std::move(entry));
		}
		for (const auto& slot: view.field)
		{
			nlohmann::json entry
			{
					{"zone", name(slot.zone)},
					{"card", slot.card ? card(*slot.card) : nlohmann::json(nullptr)}
			};
			if (slot.player)
			{
				entry["player"] = name(*slot.player);
			}
			if (slot.column)
			{
				entry["column"] = std::to_underlying(*slot.column);
			}

			result["field"].push_back(std::move(entry));
		}

		// 接收者已由视图构建器过滤,仅交付本席可见的有序卡密
		for (const auto& disclosure: view.disclosures)
		{
			result["disclosures"].push_back(nlohmann::json{{"cards", disclosure.cards}});
		}

		return result;
	}
}
