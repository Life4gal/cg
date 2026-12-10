#include <cg/state/card.hpp>

#include <algorithm>

#include <libassert/assert.hpp>

namespace cg::state
{
	auto CardInstance::state() noexcept -> CardState&
	{
		return state_;
	}

	CardInstance::CardInstance(const domain::Player owner, const std::optional<domain::CardCode> code) noexcept
		: state_
		{
				.code = code,
				.owner = owner,
				.controller = owner,
				.placement = domain::NotExistPlacement{},
				.overlays = {},
				.face_up_generation = 0,
				.properly_summoned = false,
				.token = false,
				.cannot_attack_turn = std::nullopt,
				.attacked_turn = std::nullopt,
				.move_provenance =
				{
						//
				},
				.summon_record =
				{
						//
				},
		} {}

	auto CardInstance::state() const noexcept -> const CardState&
	{
		return state_;
	}

	auto CardInstance::has_code() const noexcept -> bool
	{
		return state_.code.has_value();
	}

	auto CardInstance::code() const noexcept -> std::optional<domain::CardCode>
	{
		return state_.code;
	}

	auto CardInstance::owner() const noexcept -> domain::Player
	{
		return state_.owner;
	}

	auto CardInstance::controller() const noexcept -> domain::Player
	{
		return state_.controller;
	}

	auto CardInstance::placement() const noexcept -> const domain::Placement&
	{
		return state_.placement;
	}

	auto CardInstance::overlays() const noexcept -> const reference_slots_type&
	{
		// 卡牌里侧表示不影响超量素材
		return state_.overlays;
	}

	auto CardInstance::face_up_generation() const noexcept -> std::uint32_t
	{
		return state_.face_up_generation;
	}

	auto CardInstance::properly_summoned() const noexcept -> bool
	{
		return state_.properly_summoned;
	}

	auto CardInstance::is_token() const noexcept -> bool
	{
		return state_.token;
	}

	auto CardInstance::cannot_attack_turn() const noexcept -> std::optional<domain::TurnId>
	{
		return state_.cannot_attack_turn;
	}

	auto CardInstance::cannot_attack(const domain::TurnId turn_id) const noexcept -> bool
	{
		return state_.cannot_attack_turn.has_value() && *state_.cannot_attack_turn == turn_id;
	}

	auto CardInstance::has_attacked(const domain::TurnId turn_id) const noexcept -> bool
	{
		return state_.attacked_turn.has_value() && *state_.attacked_turn == turn_id;
	}

	auto CardInstance::attacked_turn() const noexcept -> std::optional<domain::TurnId>
	{
		return state_.attacked_turn;
	}

	auto CardInstance::move_provenance() const noexcept -> const CardState::MoveProvenance&
	{
		return state_.move_provenance;
	}

	auto CardInstance::summon_record() const noexcept -> const CardState::SummonRecord&
	{
		return state_.summon_record;
	}
}
