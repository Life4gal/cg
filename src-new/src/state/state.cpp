#include <cg/state/state.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	State::QueryData::QueryData(const State& state) noexcept
		: instances{state.instances_},
		  turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_} {}

	State::ModifyData::ModifyData(State& state) noexcept
		: instances{state.instances_},
		  turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_} {}

	State::State(const std::optional<domain::Player> viewer) noexcept
		: viewer_{viewer},
		  turn_id_{0},
		  hidden_data_
		  {
				  .opponent_deck = 0,
				  .opponent_extra_deck = 0,
				  .opponent_hand = 0,
				  .opponent_banished = 0,
		  } {}

	auto State::reset() noexcept -> void
	{
		// 移除所有实例
		instances_.clear();
		// viewer无需重置
		// 重置回合
		turn_id_ = domain::TurnId{0};
		// 重置游戏场地
		field_.reset();
		// 重置隐藏数据
		hidden_data_ =
		{
				.opponent_deck = 0,
				.opponent_extra_deck = 0,
				.opponent_hand = 0,
				.opponent_banished = 0,
		};
	}

	auto State::create_card(const domain::Player owner, const std::optional<domain::CardCode> code) noexcept -> CardInstance&
	{
		return instances_.emplace_back(owner, code);
	}

	auto State::viewer() const noexcept -> std::optional<domain::Player>
	{
		return viewer_;
	}
}
