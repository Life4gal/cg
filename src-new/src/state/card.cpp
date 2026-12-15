#include <cg/state/card.hpp>

#include <algorithm>

#include <libassert/assert.hpp>

namespace cg::state
{
	CardRelation::CardRelation(const reference_slot_type card) noexcept
		: card_{card},
		  generation_{card.get().state().generation} {}

	auto CardRelation::card() const noexcept -> reference_slot_type
	{
		return card_;
	}

	auto CardRelation::related() const noexcept -> bool
	{
		return generation_ == card_.get().state().generation;
	}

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
				.permanent_flags = {},
				.turn_flags = {},
				.overlays = {},
				.generation = 0,
				.move_provenance =
				{
						//
				},
				.summon_record =
				{
						//
				},
				.script_states = {},
				.effect_uses = {},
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

	auto CardInstance::permanent_flags() const noexcept -> utility::EnumMask<PermanentFlag>
	{
		return state_.permanent_flags;
	}

	auto CardInstance::is_token() const noexcept -> bool
	{
		return permanent_flags().contains(PermanentFlag::TOKEN);
	}

	auto CardInstance::properly_summoned() const noexcept -> bool
	{
		return permanent_flags().contains(PermanentFlag::PROPERLY_SUMMONED);
	}

	auto CardInstance::summon_negated() const noexcept -> bool
	{
		return permanent_flags().contains(PermanentFlag::SUMMON_NEGATED);
	}

	auto CardInstance::turn_flags() const noexcept -> utility::EnumMask<TurnFlag>
	{
		return state_.turn_flags;
	}

	auto CardInstance::summoned() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::SUMMONED);
	}

	auto CardInstance::flip_summoned() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::FLIP_SUMMONED);
	}

	auto CardInstance::flipped() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::FLIPPED);
	}

	auto CardInstance::position_changed() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::POSITION_CHANGED);
	}

	auto CardInstance::has_attacked() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::ATTACKED);
	}

	auto CardInstance::cannot_attack() const noexcept -> bool
	{
		return turn_flags().contains(TurnFlag::CANNOT_ATTACK);
	}

	auto CardInstance::move_provenance() const noexcept -> const MoveProvenance&
	{
		return state_.move_provenance;
	}

	auto CardInstance::summon_record() const noexcept -> const SummonRecord&
	{
		return state_.summon_record;
	}

	auto CardInstance::script_states() const noexcept -> const ScriptStatePerCardList&
	{
		return state_.script_states;
	}

	auto CardInstance::effect_uses() const noexcept -> const EffectUseList&
	{
		return state_.effect_uses;
	}
}
