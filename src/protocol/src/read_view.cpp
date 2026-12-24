#include <cg/protocol/read.hpp>

#include <ranges>

namespace cg::protocol
{
	auto read_markers(const nlohmann::json& value) noexcept(false) -> utility::EnumMask<domain::LinkMarker>
	{
		require(value.is_array() && !value.empty() && value.size() <= magic_enum::enum_count<domain::LinkMarker>());

		utility::EnumMask<domain::LinkMarker> result{};
		for (const auto& item: value)
		{
			const auto marker = named<domain::LinkMarker>(item);
			require(!result.contains(marker));
			result.add_with(marker);
		}

		return result;
	}

	namespace
	{
		[[nodiscard]] auto read_card(const nlohmann::json& value) noexcept(false) -> flow::PlayerView::Card
		{
			const flow::PlayerView::Card card
			{
					.owner = named<domain::Player>(value.at("owner")),
					.controller = named<domain::Player>(value.at("controller")),
					.code = optional_field(value, "code", code_of),
					.column = std::nullopt,
					.position = optional_field(value, "position", named<domain::Position>),
			};
			require(value.size() == 2uz + card.code.has_value() + card.position.has_value());

			return card;
		}

		[[nodiscard]] auto read_zone(const nlohmann::json& value) noexcept(false) -> flow::PlayerView::Zone
		{
			require(value.size() == 4);

			flow::PlayerView::Zone zone
			{
					.player = named<domain::Player>(value.at("player")),
					.zone = named<domain::Zone>(value.at("zone")),
					.count = number<std::size_t>(value.at("count")),
					.cards = array_of(value.at("cards"), read_card),
			};
			require(zone.zone != domain::Zone::OVERLAY && zone.cards.size() <= zone.count);

			return zone;
		}

		[[nodiscard]] auto read_slot(const nlohmann::json& value) noexcept(false) -> flow::PlayerView::FieldSlot
		{
			flow::PlayerView::FieldSlot slot
			{
					.player = optional_field(value, "player", named<domain::Player>),
					.zone = named<domain::Zone>(value.at("zone")),
					.column = optional_field(value, "column", column_of),
					.card = std::nullopt,
					.overlays = {},
					.link_marker = {},
			};
			require(value.size() == 2uz + slot.player.has_value() + slot.column.has_value() + value.contains("overlays") + value.contains("link_marker"));

			check_slot(slot.zone, slot.player, slot.column);
			if (const auto& card = value.at("card"); !card.is_null())
			{
				slot.card = read_card(card);
				slot.card->column = slot.column;
			}

			if (value.contains("overlays"))
			{
				require(slot.card && (slot.zone == domain::Zone::MONSTER || slot.zone == domain::Zone::EXTRA_MONSTER));
				slot.overlays = array_of(
					value.at("overlays"),
					[](const nlohmann::json& material) noexcept(false) -> flow::PlayerView::Overlay
					{
						require(material.size() == 2);
						return
						{
								.code = code_of(material.at("code")),
								.owner = named<domain::Player>(material.at("owner"))
						};
					}
				);
				require(!slot.overlays.empty());
			}

			if (value.contains("link_marker"))
			{
				require(slot.card && slot.card->code && slot.card->position == domain::Position::FACE_UP_ATTACK && domain::monster_zones.contains(slot.zone));
				require(!slot.player || slot.player == slot.card->controller);

				slot.link_marker = read_markers(value.at("link_marker"));
			}

			return slot;
		}
	}

	auto read_view(const nlohmann::json& value) noexcept(false) -> flow::PlayerView
	{
		require(value.size() == 9);

		flow::PlayerView view{};
		// 仅在初始化完成后发送局面.首次绑定可能只有bound
		view.initialized = true;
		view.viewer = named<domain::Player>(value.at("viewer"));
		view.turn_id = domain::TurnId{number<std::underlying_type_t<domain::TurnId>>(value.at("turn_id"))};
		view.turn_player = named<domain::Player>(value.at("turn_player"));
		view.phase = named<domain::Phase>(value.at("phase"));

		const auto& points = value.at("life_points");
		require(points.is_array() && points.size() == view.life_points.size());
		for (auto [index, life]: view.life_points | std::views::enumerate)
		{
			life = number<decltype(view.life_points)::value_type>(points.at(index));
		}

		if (const auto& outcome = value.at("outcome");
			!outcome.is_null())
		{
			require(outcome.size() == 2);
			view.outcome.emplace();
			view.outcome->reason = named<domain::WinReason>(outcome.at("reason"));
			if (const auto& winner = outcome.at("winner"); !winner.is_null())
			{
				view.outcome->winner = named<domain::Player>(winner);
			}
		}

		view.zones = array_of(value.at("zones"), read_zone);
		view.field = array_of(value.at("field"), read_slot);

		// 消息只证明本席收到了展示,其他席位的可见性由服务端独立维护
		const auto& disclosures = value.at("disclosures");
		require(disclosures.is_array());
		for (const auto& item: disclosures)
		{
			require(item.size() == 1);
			view.disclosures.push_back({.viewers = utility::EnumMask{view.viewer}, .cards = array_of(item.at("cards"), code_of)});
		}

		return view;
	}
}
