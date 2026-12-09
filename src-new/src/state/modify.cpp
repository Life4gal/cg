#include <cg/state/modify.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	auto Modify::get_data() noexcept -> State::ModifyData
	{
		// 静默诸如`将成员函数设为const`的提示/警告
		std::ignore = this;

		return State::ModifyData{state_};
	}

	Modify::Modify(State& state) noexcept
		: state_{state} {}

	auto Modify::acquire(const reference_slot_type card) noexcept -> CardInstance&
	{
		const auto data = get_data();
		auto& instances = data.instances.get();

		// return const_cast<CardInstance&>(card.get());
		auto it = std::ranges::find(instances, card.get());
		LIBASSERT_DEBUG_ASSERT(it != instances.end());
		return *it;
	}

	auto Modify::set_turn_id(const domain::TurnId new_turn_id) noexcept -> void
	{
		const auto data = get_data();
		auto& turn_id = data.turn_id.get();

		turn_id = new_turn_id;
	}

	auto Modify::set_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> value) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.set_life_points(player, value);
	}

	auto Modify::change_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.change_life_points(player, delta);
	}

	auto Modify::shuffle_deck(const domain::Player player, std::mt19937_64& random) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.shuffle_deck(player, random);
	}

	auto Modify::set_hidden_data(const HiddenData& new_data) noexcept -> void
	{
		const auto data = get_data();
		auto& hidden_data = data.hidden_data.get();

		hidden_data = new_data;
	}

	auto Modify::place(CardInstance& card, const domain::Player controller, const domain::Placement placement) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		CardInstance::ModifyData card_data{card};

		field.remove(card);

		card_data.set_controller(controller);
		card_data.set_placement(placement);

		if (domain::is_in_bag(placement))
		{
			field.place(card.owner(), card, placement);
		}
		else
		{
			field.place(controller, card, placement);
		}
	}

	auto Modify::place(CardInstance& card, const domain::Player controller, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		CardInstance::ModifyData card_data{card};

		field.remove(card);

		card_data.set_controller(controller);
		card_data.set_placement(domain::placement_of(placement));

		field.place(card.owner(), card, placement, rdp);
	}

	auto Modify::place(CardInstance& card, const domain::Placement placement) noexcept -> void
	{
		place(card, card.controller(), placement);
	}

	auto Modify::place(CardInstance& card, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		place(card, card.controller(), placement, rdp);
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::Placement placement
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		CardInstance::ModifyData card_data{card};

		card_data.set_move_provenance(
			{
					.controller = card.controller(),
					.reason = reason,
					.turn_id = turn_id,
					.placement = card.placement(),
					.effect = std::nullopt
			}
		);

		this->place(card, controller, placement);
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::AnyBagPlacement placement,
		const domain::ReturnDeckPlacement rdp
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		CardInstance::ModifyData card_data{card};

		card_data.set_move_provenance(
			{
					.controller = card.controller(),
					.reason = reason,
					.turn_id = turn_id,
					.placement = card.placement(),
					.effect = std::nullopt
			}
		);

		this->place(card, controller, placement, rdp);
	}

	auto Modify::move_to_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::move_to_deck_top(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::TOP);
	}

	auto Modify::move_to_extra_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::EXTRA_DECK);
		const domain::ExtraDeckPlacement placement{.index = static_cast<domain::ExtraDeckPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_hand(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::HAND);
		const domain::HandPlacement placement{.index = static_cast<domain::HandPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_graveyard(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::GRAVEYARD);
		const domain::GraveyardPlacement placement{.index = static_cast<domain::GraveyardPlacement::size_type>(index)};

		move_to(card, card.owner(), reason, placement, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::move_to_banished(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::BANISHED);
		const domain::BanishedPlacement placement{.index = static_cast<domain::BanishedPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::MonsterPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_monster(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::MonsterPlacement placement
	) noexcept -> void
	{
		move_to(card, controller, reason, placement);
	}

	auto Modify::move_to_extra_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::ExtraMonsterPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_spell_trap(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::SpellTrapPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_field_spell(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::FieldSpellPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::set_summon_record(
		CardInstance& card,
		const utility::EnumMask<domain::CardSubtype> subtypes,
		const domain::Player controller,
		const domain::SummonMethod method,
		const domain::Placement from,
		reference_slots_type materials
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		set_summon_record(card, subtypes, controller, method, turn_id, from, std::move(materials));
	}

	auto Modify::set_summon_record(
		CardInstance& card,
		const utility::EnumMask<domain::CardSubtype> subtypes,
		const domain::Player controller,
		const domain::SummonMethod method,
		const domain::TurnId turn_id,
		const domain::Placement from,
		reference_slots_type materials
	) noexcept -> void
	{
		std::ignore = this;

		CardInstance::ModifyData card_data{card};

		card_data.set_summon_record(
			{
					.controller = controller,
					.method = method,
					.turn_id = turn_id,
					.from = from,
					.materials = std::move(materials),
			},
			subtypes
		);
	}

	auto Modify::prevent_attack(CardInstance& card) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		CardInstance::ModifyData card_data{card};

		card_data.prevent_attack(turn_id);
	}

	auto Modify::mark_attacked(CardInstance& card) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		mark_attacked(card, turn_id);
	}

	auto Modify::mark_attacked(CardInstance& card, const domain::TurnId turn_id) noexcept -> void
	{
		std::ignore = this;

		CardInstance::ModifyData card_data{card};

		card_data.mark_attacked(turn_id);
	}

	auto Modify::add_overlay(CardInstance& card, const CardInstance& material) noexcept -> void
	{
		std::ignore = this;

		CardInstance::ModifyData card_data{card};

		card_data.add_overlay(material);
	}

	auto Modify::remove_overlay(CardInstance& card, const CardInstance& material) noexcept -> void
	{
		std::ignore = this;

		CardInstance::ModifyData card_data{card};

		card_data.remove_overlay(material);
	}
}
