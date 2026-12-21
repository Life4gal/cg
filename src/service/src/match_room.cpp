#include <cg/service/match_room.hpp>

#include <array>
#include <mutex>

#include <cg/service/delivery_queue.hpp>

namespace cg::service
{
	class MatchRoom::State
	{
	public:
		class Seat
		{
		public:
			generation_type generation{0};
			bool connected{false};
			DeliveryQueue delivery;
		};

		std::mutex mutex;
		std::array<Seat, 2> seats;
		// 驱动借用记录,先销毁驱动再移交记录
		std::optional<flow::MatchRecord> record;
		std::optional<MatchDriver> driver;
		errors_type errors;
		DeliveryLimits limits;

		State(const session_type session, const content::CardSet& cards, const flow::DuelConfig& config, const bool recording, const DeliveryLimits capacity) noexcept
			: limits{capacity}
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

		[[nodiscard]] auto full() const noexcept -> bool
		{
			return seats[0].delivery.full(limits) || seats[1].delivery.full(limits);
		}

		// 入口拒绝保留待答和队列,执行中途失败仍须同步双方实际局面
		[[nodiscard]] auto publish(flow::result_type<MatchUpdate> result) -> flow::result_type<>
		{
			if (!result)
			{
				return std::unexpected{std::move(result.error())};
			}
			if (result->execution_error)
			{
				errors.push_back(std::move(*result->execution_error));
			}

			seats[0].delivery.push(std::move(result->first));
			seats[1].delivery.push(std::move(result->second));

			return {};
		}

		// 先检查双方容量,接受输入后即使超过字节水位也必须完整保存本步
		template<typename Operation>
		[[nodiscard]] auto advance(const Seat& seat, Operation operation) -> Connection::result_type<>
		{
			if (seat.delivery.acknowledged() != seat.delivery.sequence())
			{
				return std::unexpected{DeliveryError::CATCHING_UP};
			}

			if (full())
			{
				return std::unexpected{DeliveryError::QUEUE_FULL};
			}

			return
					this->publish(operation()).transform_error(
						[](const flow::Rejection& error) noexcept -> domain::RejectReason
						{
							return error.reason;
						}
					);
		}
	};

	MatchRoom::Connection::Connection(const std::shared_ptr<State>& state, const domain::Player player, const generation_type generation) noexcept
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

		return operation(*state, seat);
	}

	auto MatchRoom::Connection::next() const noexcept -> result_type<message_type>
	{
		return access<message_type>(
			[]([[maybe_unused]] const State& state, State::Seat& seat) noexcept -> message_type
			{
				return seat.delivery.next();
			}
		);
	}

	auto MatchRoom::Connection::acknowledge(const sequence_type sequence) const noexcept -> result_type<>
	{
		return access<void>(
			[sequence]([[maybe_unused]] const State& state, State::Seat& seat) -> result_type<>
			{
				if (!seat.delivery.acknowledge(sequence))
				{
					return std::unexpected{DeliveryError::INVALID_ACK};
				}
				return {};
			}
		);
	}

	auto MatchRoom::Connection::synchronize() const noexcept -> result_type<PlayerSynchronization>
	{
		return access<PlayerSynchronization>(
			[&](State& state, const State::Seat& seat) -> result_type<PlayerSynchronization>
			{
				PlayerSynchronization result
				{
						.acknowledged = seat.delivery.acknowledged(),
						.sequence = seat.delivery.sequence(),
						.current = std::nullopt
				};

				if (result.sequence != 0)
				{
					auto current = state.driver->reconnect(player_);
					if (!current)
					{
						return std::unexpected{current.error().reason};
					}
					result.current = *std::move(current);
				}

				return result;
			}
		);
	}

	auto MatchRoom::Connection::expand(const flow::CatalogAction action) const noexcept -> result_type<std::optional<flow::PlayerActionView>>
	{
		return access<std::optional<flow::PlayerActionView>>(
			[&](const State& state, State::Seat&) noexcept -> result_type<std::optional<flow::PlayerActionView>>
			{
				return
						state.driver->expand(player_, action).transform_error(
							[](const flow::Rejection& error) noexcept -> domain::RejectReason
							{
								return error.reason;
							}
						);
			}
		);
	}

	auto MatchRoom::Connection::start(const flow::CatalogId& id, const flow::PlayerActionInput& input) const noexcept -> result_type<>
	{
		return access<void>(
			[&](State& state, const State::Seat& seat) noexcept -> result_type<>
			{
				return state.advance(
					seat,
					[&] noexcept -> flow::result_type<MatchUpdate>
					{
						return state.driver->start(player_, id, input);
					}
				);
			}
		);
	}

	auto MatchRoom::Connection::reply(const flow::DecisionId& id, indices_type indices) const noexcept -> result_type<>
	{
		return access<void>(
			[&](State& state, const State::Seat& seat) noexcept -> result_type<>
			{
				return state.advance(
					seat,
					[&] noexcept -> flow::result_type<MatchUpdate>
					{
						return state.driver->reply(player_, id, std::move(indices));
					}
				);
			}
		);
	}

	auto MatchRoom::Connection::disconnect() const noexcept -> result_type<>
	{
		return access<void>(
			[]([[maybe_unused]] const State& state, State::Seat& seat) noexcept -> result_type<>
			{
				seat.connected = false;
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

	MatchRoom::MatchRoom(const session_type session, const content::CardSet& cards, const flow::DuelConfig& config, const bool record, const DeliveryLimits limits) noexcept
		: state_{std::make_shared<State>(session, cards, config, record, limits)} {}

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
		seat.delivery.rebind();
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

		if (state.full())
		{
			return flow::fail(domain::RejectReason::INVALID_TARGET, "delivery capacity exhausted");
		}

		return state.publish(state.driver->initialize());
	}

	auto MatchRoom::take_errors() noexcept -> errors_type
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
			seat.delivery = {};
		}

		state.driver.reset();
		return std::exchange(state.record, std::nullopt);
	}
}
