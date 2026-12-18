#include <cg/service/match_room.hpp>

#include <array>
#include <deque>
#include <mutex>

namespace cg::service
{
	class MatchRoom::State
	{
	public:
		class Seat
		{
		public:
			std::uint64_t generation{0};
			bool connected{false};
			std::deque<flow::PlayerUpdate> updates;

			auto deliver(flow::PlayerUpdate update) -> void
			{
				if (connected)
				{
					updates.push_back(std::move(update));
				}
			}
		};

		std::mutex mutex;
		std::array<Seat, 2> seats;
		// 驱动借用记录,先销毁驱动再移交记录
		std::optional<flow::MatchRecord> record;
		std::optional<flow::MatchDriver> driver;
		std::vector<flow::Rejection> errors;
		bool initialized;

		State(const std::uint64_t session, const content::CardSet& cards, const flow::DuelConfig& config, const bool recording)
			: initialized{false}
		{
			if (recording)
			{
				driver.emplace(session, cards, config, record.emplace());
			}
			else
			{
				driver.emplace(session, cards, config);
			}
		}

		State(const State&) noexcept = delete;
		auto operator=(const State&) noexcept -> State& = delete;
		State(State&&) noexcept = delete;
		auto operator=(State&&) noexcept -> State& = delete;

		~State() noexcept = default;

		// 入口拒绝保留待答和队列,执行中途失败仍须同步双方实际局面
		[[nodiscard]] auto publish(flow::result_type<flow::MatchUpdate> result) -> flow::result_type<>
		{
			if (!result)
			{
				return std::unexpected{std::move(result.error())};
			}
			if (result->execution_error)
			{
				errors.push_back(std::move(*result->execution_error));
			}

			seats[0].deliver(std::move(result->first));
			seats[1].deliver(std::move(result->second));
			return {};
		}
	};

	MatchRoom::Connection::Connection(const std::shared_ptr<State>& state, const domain::Player player, const std::uint64_t generation) noexcept
		: state_{state}, player_{player}, generation_{generation} {}

	template<typename T, typename Operation>
	auto MatchRoom::Connection::access(Operation operation) const noexcept -> result_type<T>
	{
		const auto state = state_.lock();
		if (!state)
		{
			return std::unexpected{Disconnected{}};
		}

		// 在同一临界区校验连接并操作对局,避免换线后旧请求继续执行
		const std::lock_guard lock{state->mutex};
		auto& seat = state->seats[std::to_underlying(player_)];

		if (!seat.connected || seat.generation != generation_)
		{
			return std::unexpected{Disconnected{}};
		}

		return operation(*state, seat).transform_error(
			[](const flow::Rejection& error) noexcept -> error_type
			{
				return error.reason;
			}
		);
	}

	auto MatchRoom::Connection::receive() const noexcept -> result_type<std::optional<flow::PlayerUpdate>>
	{
		return access<std::optional<flow::PlayerUpdate>>(
			[](State&, State::Seat& seat) noexcept -> flow::result_type<std::optional<flow::PlayerUpdate>>
			{
				if (seat.updates.empty())
				{
					return std::nullopt;
				}

				auto update = std::move(seat.updates.front());
				seat.updates.pop_front();
				return update;
			}
		);
	}

	auto MatchRoom::Connection::expand(const flow::CatalogAction action) const noexcept -> result_type<std::optional<flow::PlayerActionView>>
	{
		return access<std::optional<flow::PlayerActionView>>(
			[&](const State& state, State::Seat&) noexcept -> flow::result_type<std::optional<flow::PlayerActionView>>
			{
				return state.driver->expand(player_, action);
			}
		);
	}

	auto MatchRoom::Connection::start(const flow::CatalogId& id, const std::size_t index) const noexcept -> result_type<>
	{
		return access<void>(
			[&](State& state, State::Seat&) noexcept -> flow::result_type<>
			{
				return state.publish(state.driver->start(player_, id, index));
			}
		);
	}

	auto MatchRoom::Connection::reply(const flow::DecisionId& id, std::vector<std::size_t> indices) const noexcept -> result_type<>
	{
		return access<void>(
			[&](State& state, State::Seat&) noexcept -> flow::result_type<>
			{
				return state.publish(state.driver->reply(player_, id, std::move(indices)));
			}
		);
	}

	auto MatchRoom::Connection::disconnect() const noexcept -> result_type<>
	{
		return access<void>(
			[](State&, State::Seat& seat) noexcept -> flow::result_type<>
			{
				seat.connected = false;
				seat.updates.clear();
				return {};
			}
		);
	}

	auto MatchRoom::get_state() noexcept -> State&
	{
		// 抑制const
		std::ignore = this;

		return *state_;
	}

	MatchRoom::MatchRoom(const std::uint64_t session, const content::CardSet& cards, const flow::DuelConfig& config, const bool record) noexcept
		: state_{std::make_shared<State>(session, cards, config, record)} {}

	auto MatchRoom::connect(const domain::Player player) noexcept -> flow::result_type<Connection>
	{
		auto& state = get_state();

		const std::lock_guard lock{state.mutex};
		if (!state.driver)
		{
			return flow::fail(domain::RejectReason::DUEL_FINISHED, "room closed");
		}
		if (player != domain::Player::FIRST && player != domain::Player::SECOND)
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "invalid seat");
		}

		auto& seat = state.seats[std::to_underlying(player)];
		if (state.initialized)
		{
			auto current = state.driver->reconnect(player);
			if (!current)
			{
				return std::unexpected{std::move(current.error())};
			}
			seat.updates.clear();
			seat.updates.push_back(*std::move(current));
		}

		seat.connected = true;
		seat.generation += 1;
		return Connection{state_, player, seat.generation};
	}

	auto MatchRoom::initialize() noexcept -> flow::result_type<>
	{
		auto& state = get_state();

		const std::lock_guard lock{state.mutex};
		if (!state.driver)
		{
			return flow::fail(domain::RejectReason::DUEL_FINISHED, "room closed");
		}
		if (!state.seats[0].connected || !state.seats[1].connected)
		{
			return flow::fail(domain::RejectReason::NOT_INITIALIZED, "both seats must be connected");
		}

		auto result = state.publish(state.driver->initialize());
		if (result)
		{
			state.initialized = true;
		}

		return result;
	}

	auto MatchRoom::take_errors() noexcept -> std::vector<flow::Rejection>
	{
		auto& state = get_state();

		const std::lock_guard lock{state.mutex};
		return std::exchange(state.errors, {});
	}

	auto MatchRoom::close() noexcept -> std::optional<flow::MatchRecord>
	{
		auto& state = get_state();

		const std::lock_guard lock{state.mutex};
		for (auto& seat: state.seats)
		{
			seat.connected = false;
			seat.updates.clear();
		}

		state.driver.reset();
		return std::exchange(state.record, std::nullopt);
	}
}
