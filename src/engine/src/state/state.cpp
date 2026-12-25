#include <cg/state/state.hpp>

#include <algorithm>
#include <limits>
#include <ranges>
#include <vector>

#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	State::QueryData::QueryData(const State& state) noexcept
		: instances{state.instances_},
		  turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_},
		  player_states{state.player_states_},
		  lingering_modifiers{state.lingering_modifiers_},
		  limited_special_summons{state.limited_special_summons_} {}

	State::ModifyData::ModifyData(State& state) noexcept
		: instances{state.instances_},
		  turn_id{state.turn_id_},
		  field{state.field_},
		  hidden_data{state.hidden_data_},
		  player_states{state.player_states_},
		  lingering_modifiers{state.lingering_modifiers_},
		  limited_special_summons{state.limited_special_summons_} {}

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
		// 重置玩家级脚本状态
		player_states_[std::to_underlying(domain::Player::FIRST)].clear();
		player_states_[std::to_underlying(domain::Player::SECOND)].clear();
		// 重置持续修饰
		lingering_modifiers_.clear();
		limited_special_summons_ = {};
	}

	auto State::create_card(const domain::Player owner, const std::optional<domain::CardCode> code) noexcept -> CardInstance&
	{
		return instances_.emplace_back(owner, code);
	}

	auto State::viewer() const noexcept -> std::optional<domain::Player>
	{
		return viewer_;
	}

	auto State::hash() const noexcept -> std::uint64_t
	{
		constexpr std::uint64_t offset_basis = 14695981039346656037ull;
		constexpr std::uint64_t prime = 1099511628211ull;

		const Query query{*this};

		std::uint64_t result = offset_basis;

		const auto mix = [&result](const std::uint64_t value) noexcept -> void
		{
			result ^= value;
			result *= prime;
		};

		const auto mix_code = [&mix](const std::optional<domain::CardCode> code) noexcept -> void
		{
			mix(code.has_value() ? 1ull : 0ull);
			mix(code.has_value() ? static_cast<std::uint64_t>(*code) : 0ull);
		};

		const auto mix_placement = [&mix](const domain::Placement& placement) noexcept -> void
		{
			mix(static_cast<std::uint64_t>(placement.index()));

			std::visit(
				[&mix](const auto& value) noexcept -> void
				{
					if constexpr (requires { value.column; })
					{
						mix(static_cast<std::uint64_t>(value.column));
					}
					if constexpr (requires { value.position; })
					{
						mix(static_cast<std::uint64_t>(value.position));
					}
					if constexpr (requires { value.index; })
					{
						mix(static_cast<std::uint64_t>(value.index));
					}
				},
				placement
			);
		};

		// ---- 全局 ----

		mix(static_cast<std::uint64_t>(turn_id_));
		mix(static_cast<std::uint64_t>(hidden_data_.opponent_deck));
		mix(static_cast<std::uint64_t>(hidden_data_.opponent_extra_deck));
		mix(static_cast<std::uint64_t>(hidden_data_.opponent_hand));
		mix(static_cast<std::uint64_t>(hidden_data_.opponent_banished));

		// 玩家级脚本状态
		for (const auto& states: player_states_)
		{
			mix(static_cast<std::uint64_t>(states.size()));
			for (const auto& entry: states)
			{
				mix(static_cast<std::uint64_t>(entry.key.raw()));
				mix(static_cast<std::uint64_t>(entry.lifetime));
				mix(static_cast<std::uint64_t>(entry.value));
			}
		}

		// 持续修饰(按 source/target 的卡密混合:引用本身不稳定)
		mix(static_cast<std::uint64_t>(lingering_modifiers_.size()));
		for (const auto& modifier: lingering_modifiers_)
		{
			mix_code(modifier.source.get().code());
			mix_code(modifier.target.get().code());
			mix(static_cast<std::uint64_t>(modifier.primitive));
			mix(static_cast<std::uint64_t>(modifier.lifetime));
			mix(static_cast<std::uint64_t>(modifier.args.size()));
			for (const auto arg: modifier.args)
			{
				mix(static_cast<std::uint64_t>(arg));
			}
		}

		for (const auto& codes: limited_special_summons_)
		{
			mix(codes.size());
			for (const auto code: codes)
			{
				mix(static_cast<std::uint64_t>(code));
			}
		}

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			mix(static_cast<std::uint64_t>(query.life_points(player)));
		}

		// ---- 每张实例 ----

		for (const auto& card: instances_)
		{
			// CardState::code
			mix_code(card.code());
			// CardState::owner
			mix(static_cast<std::uint64_t>(card.owner()));
			// CardState::controller
			mix(static_cast<std::uint64_t>(card.controller()));
			// CardState::placement
			mix_placement(card.placement());
			// CardState::permanent_flags
			mix(static_cast<std::uint64_t>(card.state().permanent_flags.value()));
			// CardState::turn_flags
			mix(static_cast<std::uint64_t>(card.state().turn_flags.value()));
			// CardState::overlays
			mix(static_cast<std::uint64_t>(card.overlays().size()));
			std::ranges::for_each(card.overlays(), mix_code, &CardInstance::code);
			// CardState::generation
			mix(static_cast<std::uint64_t>(card.state().generation));
			// CardState::move_provenance
			const auto& move = card.move_provenance();
			mix(static_cast<std::uint64_t>(move.controller));
			mix(static_cast<std::uint64_t>(move.reason.value()));
			mix(static_cast<std::uint64_t>(move.turn_id));
			mix_placement(move.placement);
			mix(move.effect.has_value() ? 1ull : 0ull);
			if (move.effect.has_value())
			{
				mix(static_cast<std::uint64_t>(move.effect->code));
				mix(static_cast<std::uint64_t>(move.effect->index));
			}
			// CardState::summon_record
			const auto& summon = card.summon_record();
			mix(static_cast<std::uint64_t>(summon.controller));
			mix(static_cast<std::uint64_t>(summon.method));
			mix(static_cast<std::uint64_t>(summon.turn_id));
			mix_placement(summon.from);
			mix(static_cast<std::uint64_t>(summon.materials.size()));
			std::ranges::for_each(summon.materials, mix_code, &CardInstance::code);
			// CardState::effect_uses
			mix(static_cast<std::uint64_t>(card.effect_uses().size()));
			// FIXME(OPT): CardState::effect_uses中记录的顺序是否有影响?
			for (const auto& use: card.effect_uses())
			{
				mix(static_cast<std::uint64_t>(use.effect));
				mix(static_cast<std::uint64_t>(use.kind));
				mix(static_cast<std::uint64_t>(use.user));
				mix(static_cast<std::uint64_t>(use.count));
				mix(static_cast<std::uint64_t>(use.pending));
			}

			// CardState::states(已按 key 升序)
			mix(static_cast<std::uint64_t>(card.script_states().size()));
			for (const auto& entry: card.script_states())
			{
				mix(static_cast<std::uint64_t>(entry.key.raw()));
				mix(static_cast<std::uint64_t>(entry.lifetime));

				mix(entry.payload.index());
				std::visit(
					utility::Overloaded
					{
							[&](const ScriptStatePerCard::value_type& value) noexcept -> void
							{
								mix(value);
							},
							[&](const reference_slot_type& reference) noexcept -> void
							{
								mix_code(reference.get().code());
							},
							[]([[maybe_unused]] const auto& unhandled) noexcept -> void
							{
								std::unreachable();
							}
					},
					entry.payload
				);
			}
		}

		// ---- 区域成员 ----

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto zone: domain::zones)
			{
				const auto cards = query.collect_zone_card(player, zone);

				mix(static_cast<std::uint64_t>(cards.size()));

				if (zone == domain::Zone::DECK)
				{
					// 只有卡组顺序有意义
					std::ranges::for_each(cards, mix_code, &CardInstance::code);

					continue;
				}

				// 其他区域的顺序无所谓,所以需要排序后再mix
				auto codes =
						cards |
						std::views::transform(
							[](const reference_slot_type card) noexcept -> std::underlying_type_t<domain::CardCode>
							{
								if (const auto code = card.get().code();
									code.has_value())
								{
									return std::to_underlying(*code);
								}

								return std::numeric_limits<std::underlying_type_t<domain::CardCode>>::max();
							}
						) |
						std::ranges::to<std::vector<std::underlying_type_t<domain::CardCode>>>();

				std::ranges::sort(codes);
				std::ranges::for_each(codes, mix);
			}
		}

		return result;
	}
}
