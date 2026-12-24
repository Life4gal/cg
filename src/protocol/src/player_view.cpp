#include <cg/protocol/fields.hpp>

namespace cg::protocol
{
	[[nodiscard]] auto name(const domain::WinReason reason) noexcept -> std::string_view
	{
		switch (reason)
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
			case domain::Zone::OVERLAY:
			{
				return "overlay";
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}
	}

	[[nodiscard]] auto name(const domain::Phase phase) noexcept -> std::string_view
	{
		switch (phase)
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


	[[nodiscard]] auto name(const domain::LinkMarker marker) noexcept -> std::string_view
	{
		constexpr std::array names{"top", "top_right", "right", "bottom_right", "bottom", "bottom_left", "left", "top_left"};
		static_assert(names.size() == magic_enum::enum_count<domain::LinkMarker>());

		return names[std::to_underlying(marker)];
	}

	auto markers(const utility::EnumMask<domain::LinkMarker> arrows) noexcept -> nlohmann::json
	{
		auto result = nlohmann::json::array();
		for (const auto arrow: arrows)
		{
			result.push_back(name(arrow));
		}

		return result;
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
}

namespace cg::flow
{
	using protocol::name;

	auto to_json(nlohmann::json& result, const PlayerView::Card& card) noexcept -> void
	{
		result =
		{
				{"owner", name(card.owner)},
				{"controller", name(card.controller)}
		};

		if (card.code)
		{
			result["code"] = std::to_underlying(*card.code);
		}

		if (card.position)
		{
			result["position"] = name(*card.position);
		}
	}

	auto to_json(nlohmann::json& result, const PlayerView::Zone& zone) noexcept -> void
	{
		result =
		{
				{"player", name(zone.player)},
				{"zone", name(zone.zone)},
				{"count", zone.count},
				{"cards", zone.cards}
		};
	}

	auto to_json(nlohmann::json& result, const PlayerView::FieldSlot& slot) noexcept -> void
	{
		result =
		{
				{"zone", name(slot.zone)},
				{"card", slot.card ? nlohmann::json(*slot.card) : nlohmann::json(nullptr)}
		};

		if (slot.player)
		{
			result["player"] = name(*slot.player);
		}
		if (slot.column)
		{
			result["column"] = std::to_underlying(*slot.column);
		}
		if (!slot.link_marker.empty())
		{
			result["link_marker"] = protocol::markers(slot.link_marker);
		}
		if (!slot.overlays.empty())
		{
			auto& overlays = result["overlays"];

			for (const auto& material: slot.overlays)
			{
				overlays.push_back(
					{
							{"code", std::to_underlying(material.code)},
							{"owner", name(material.owner)}
					}
				);
			}
		}
	}

	auto to_json(nlohmann::json& result, const PlayerView& view) noexcept -> void
	{
		result =
		{
				{"viewer", name(view.viewer)},
				{"turn_id", std::to_underlying(view.turn_id)},
				{"turn_player", name(view.turn_player)},
				{"phase", name(view.phase)},
				{"life_points", view.life_points},
				{"outcome", nullptr},
				{"zones", view.zones},
				{"field", view.field},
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

		// 接收者已由视图构建器过滤,仅交付本席可见的有序卡密
		for (const auto& disclosure: view.disclosures)
		{
			result["disclosures"].push_back(nlohmann::json{{"cards", disclosure.cards}});
		}
	}
}
