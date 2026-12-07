#include <cg/state/state.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	State::QueryData::QueryData(const State& state) noexcept
		: turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_} {}

	State::ModifyData::ModifyData(State& state) noexcept
		: turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_} {}

	auto State::generate_instance_id() noexcept -> CardInstanceId
	{
		const auto id = next_instance_id_;
		next_instance_id_ += 1;
		return CardInstanceId{id};
	}

	State::State(const std::optional<domain::Player> viewer) noexcept
		: next_instance_id_{0},
		  viewer_{viewer},
		  turn_id_{0},
		  hidden_data_
		  {
				  .opponent_deck = 0,
				  .opponent_extra_deck = 0,
				  .opponent_hand = 0,
				  .opponent_banished = 0,
		  } {}

	auto State::create_card(const domain::Player owner, const dsl::CardIdentity* identity) noexcept -> CardInstance&
	{
		const auto id = generate_instance_id();
		const auto [it, inserted] = instances_.emplace(id, CardInstance{id, owner, identity});

		LIBASSERT_DEBUG_ASSERT(inserted);
		return it->second;
	}

	auto State::find_instance(const CardInstanceId card) noexcept -> CardInstance*
	{
		const auto it = instances_.find(card);
		return it != instances_.end() ? &it->second : nullptr;
	}

	auto State::find_instance(const CardInstanceId card) const noexcept -> const CardInstance*
	{
		const auto it = instances_.find(card);
		return it != instances_.end() ? &it->second : nullptr;
	}

	auto State::viewer() const noexcept -> std::optional<domain::Player>
	{
		return viewer_;
	}
}
