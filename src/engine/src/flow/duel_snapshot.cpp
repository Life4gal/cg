#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// 恢复前一次核对所有跨实例引用和独占格位,避免重建到一半才发现冲突
		[[nodiscard]] auto validate_snapshot(const Snapshot::State& state, const content::CardSet& card_set) noexcept -> result_type<>
		{
			const auto known = [&](const Handle handle) noexcept -> bool
			{
				return state.cards.contains(handle);
			};

			const auto attached = [&](const Handle handle) noexcept -> bool
			{
				return domain::zone_of(state.cards.at(handle).placement) == domain::Zone::OVERLAY;
			};

			std::set<Handle> ordered;
			for (const auto& board: state.player_boards)
			{
				if (!std::ranges::all_of(board.deck_zones, known) || std::ranges::any_of(board.deck_zones, attached))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot deck membership");
				}

				for (const auto handle: board.selection_order)
				{
					if (!known(handle) || attached(handle) || !ordered.insert(handle).second)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot selection order");
					}
				}
			}

			// 只对当前附属关系检查唯一归属,召唤记录中的素材可能已经转移给其他宿主
			std::set<Handle> materials;
			std::set<std::tuple<domain::Zone, std::optional<domain::Player>, std::optional<domain::FieldColumn>>> occupied;
			for (const auto& card: state.cards | std::views::values)
			{
				if (domain::is_field_zone(card.placement))
				{
					const auto zone = domain::zone_of(card.placement);
					const auto column = domain::column_of(card.placement);
					const auto shared = zone == domain::Zone::EXTRA_MONSTER;

					if (column && !(shared ? std::ranges::contains(domain::extra_columns, *column) : std::ranges::contains(domain::field_columns, *column)))
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot field column");
					}

					const auto player = shared ? std::nullopt : std::optional{card.controller};
					if (!occupied.emplace(zone, player, column).second)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "snapshot places two cards in one slot");
					}
				}

				for (const auto material: card.overlays)
				{
					if (
						!domain::is_monster_zone(card.placement) ||
						!attached(material) ||
						!state.cards.at(material).code.has_value() ||
						!materials.insert(material).second
					)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot overlay membership");
					}
				}

				if (!std::ranges::all_of(card.summon_record.materials, known))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot summon material unresolved");
				}

				for (const auto& entry: card.script_states)
				{
					if (const auto* handle = std::get_if<Handle>(&entry.payload);
						handle && !known(*handle))
					{
						return fail(domain::RejectReason::INVALID_TARGET, "snapshot script state unresolved");
					}
				}
			}

			for (const auto handle: state.cards | std::views::keys)
			{
				if (attached(handle) && !materials.contains(handle))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "orphan snapshot overlay");
				}
			}

			for (const auto& card: state.cards | std::views::values)
			{
				if (
					!card.code.has_value() ||
					!domain::is_monster_zone(card.placement) ||
					domain::is_face_up_attack(card.placement)
				)
				{
					continue;
				}

				if (const auto* identity = card_set.find_script_identity(*card.code); identity && identity->subtypes.contains(domain::CardSubtype::LINK))
				{
					return fail(domain::RejectReason::WRONG_POSITION, "invalid link position in snapshot");
				}
			}

			for (const auto& modifier: state.lingering_modifiers)
			{
				if (!known(modifier.source) || !known(modifier.target))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot lingering modifier unresolved");
				}
			}

			return {};
		}
	}

	auto Duel::snapshot() const noexcept -> Snapshot
	{
		// 连锁/优先权/进行中攻击/当前窗口都不进入快照:只允许在"动作处理完"的安全同步点取快照
		LIBASSERT_DEBUG_ASSERT(!chain_window_.has_value() && "snapshot requires no chain window");
		LIBASSERT_DEBUG_ASSERT(pending_attack_ == nullptr && "snapshot requires no pending attack");
		LIBASSERT_DEBUG_ASSERT(current_windows_.empty() && "snapshot requires no active event window");

		const state::Query query{state_};

		const auto to_handle = [this](const state::reference_slot_type card) noexcept -> Handle
		{
			return handles_.handle_of(card).value_or(Handle{});
		};

		return
		{
				.random_sequence = [&] noexcept -> std::string
				{
					// 随机源:按文本序列化,恢复时同格式读回
					std::ostringstream stream{};
					stream << random_;

					return std::move(stream).str();
				}(),
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.battle_step = battle_.battle_step(),
				.damage_step = battle_.is_in_damage_step() ? battle_.damage_step() : domain::DamageStep::START,
				.normal_summoned = turn_state_.normal_summoned,
				.limited_special_summons = turn_state_.limited_special_summons,
				.outcome = outcome_,
				.state =
				{
						.cards = [&] noexcept -> std::map<Handle, Snapshot::CardState>
						{
							std::map<Handle, Snapshot::CardState> result{};

							// 所有卡牌实例
							for (const auto card: query.instances())
							{
								const auto& instance = card.get();
								const auto& card_state = instance.state();

								Snapshot::CardState record
								{
										.code = card_state.code,
										.owner = card_state.owner,
										.controller = card_state.controller,
										.placement = card_state.placement,
										.permanent_flags = card_state.permanent_flags,
										.turn_flags = card_state.turn_flags,
										.overlays = instance.overlays() | std::views::transform(to_handle) | std::ranges::to<handles_type>(),
										.generation = card_state.generation,
										.move_provenance =
										{
												.controller = card_state.move_provenance.controller,
												.reason = card_state.move_provenance.reason,
												.turn_id = card_state.move_provenance.turn_id,
												.placement = card_state.move_provenance.placement,
												.effect = card_state.move_provenance.effect,
										},
										.summon_record =
										{
												.controller = card_state.summon_record.controller,
												.method = card_state.summon_record.method,
												.turn_id = card_state.summon_record.turn_id,
												.from = card_state.summon_record.from,
												.materials = card_state.summon_record.materials | std::views::transform(to_handle) | std::ranges::to<handles_type>(),
										},
										.script_states = [&]() noexcept -> Snapshot::CardState::ScriptStatePerCardList
										{
											Snapshot::CardState::ScriptStatePerCardList script_states{};
											script_states.reserve(card_state.script_states.size());

											for (const auto& [key, lifetime, payload]: card_state.script_states)
											{
												std::visit(
													utility::Overloaded
													{
															[&](const state::ScriptStatePerCard::value_type& value) noexcept -> void
															{
																script_states.emplace_back(key, lifetime, value);
															},
															[&](const state::reference_slot_type& target) noexcept -> void
															{
																script_states.emplace_back(key, lifetime, to_handle(target));
															},
															[]([[maybe_unused]] const auto& unhandled) noexcept-> void
															{
																std::unreachable();
															}
													},
													payload
												);
											}

											return script_states;
										}(),
										.effect_uses = card_state.effect_uses,
								};

								result.emplace(to_handle(card), std::move(record));
							}

							return result;
						}(),
						.player_boards = [&] noexcept -> std::array<Snapshot::State::PlayerBoard, 2>
						{
							std::array<Snapshot::State::PlayerBoard, 2> player_boards{};

							// 双方面板:生命值、卡组顺序和列表区域的候选顺序
							for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
							{
								auto& board = player_boards[std::to_underlying(player)];
								board.life_points = query.life_points(player);

								for (const auto card: query.collect_zone_card(player, domain::Zone::DECK))
								{
									board.deck_zones.push_back(to_handle(card));
								}

								constexpr utility::EnumMask zones{domain::Zone::HAND, domain::Zone::GRAVEYARD, domain::Zone::EXTRA_DECK, domain::Zone::BANISHED};
								for (const auto card: query.collect_zones_card(player, zones))
								{
									board.selection_order.push_back(to_handle(card));
								}
							}

							return player_boards;
						}(),
						.hidden_data = query.hidden_data(),
						.player_states = query.player_states(),
						.lingering_modifiers = [&]() noexcept -> Snapshot::State::LingeringModifierList
						{
							return
									query.lingering_modifiers() |
									std::views::transform(
										[&](const state::LingeringModifier& modifier) noexcept -> Snapshot::State::LingeringModifier
										{
											return
											{
													.source = to_handle(modifier.source),
													.target = to_handle(modifier.target),
													.primitive = modifier.primitive,
													.lifetime = modifier.lifetime,
													.args = modifier.args
											};
										}
									) |
									std::ranges::to<Snapshot::State::LingeringModifierList>();
						}(),
				},
		};
	}

	auto Duel::restore(const Snapshot& snapshot) noexcept -> result_type<>
	{
		if (auto valid = validate_snapshot(snapshot.state, executor_.card_set());
			!valid.has_value())
		{
			return valid;
		}

		for (const auto& codes: snapshot.limited_special_summons)
		{
			std::set<domain::CardCode> seen;
			for (const auto code: codes)
			{
				if (const auto* script = executor_.card_set().find_script(code);
					!script ||
					!seen.insert(code).second ||
					!std::ranges::any_of(script->summons, dsl::limited_per_turn)
				)
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid special summon limit in snapshot");
				}
			}
		}

		// 随机源解析失败时保留原状态线
		std::mt19937_64 random; // NOLINT(cert-msc51-cpp)
		try
		{
			std::istringstream stream{snapshot.random_sequence};
			if (!(stream >> random) || !(stream >> std::ws).eof())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot random sequence");
			}
		}
		catch (const std::invalid_argument&)
		{
			// MSVC的随机引擎在输入截断时抛出此异常
			return fail(domain::RejectReason::INVALID_TARGET, "invalid snapshot random sequence");
		}

		initialized_ = false;
		random_ = random;
		state::Modify modify{state_};

		// ========================
		// Snapshot::turn_id + Snapshot::turn_player + Snapshot::phase ==> Turn
		// ========================

		turn_ = {snapshot.turn_player, snapshot.turn_id, snapshot.phase};

		// ========================
		// Snapshot::battle_step + Snapshot::damage_step ==> Battle
		// ========================

		battle_ = {snapshot.battle_step, snapshot.damage_step};

		// ========================
		// Snapshot::normal_summoned + Snapshot::limited_special_summons ==> TurnState
		// ========================

		turn_state_ = {};
		turn_state_.normal_summoned = snapshot.normal_summoned;
		turn_state_.limited_special_summons = snapshot.limited_special_summons;

		// ========================
		// Snapshot::outcome ==> Outcome
		// ========================

		outcome_ = snapshot.outcome;

		// ========================
		// Snapshot::state.cards ==> State + HandleTable
		// ========================

		state_.reset();
		handles_.clear();
		// 建实例并恢复handle
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			auto& instance = state_.create_card(record.owner, record.code);
			handles_.rebind(handle, instance);
		}
		// 按快照中的候选顺序放回各区,实际位置始终以卡片记录为准
		const auto place = [&](const Handle handle, const Snapshot::CardState& record) noexcept -> void
		{
			const auto resolved = handles_.resolve(handle);
			LIBASSERT_DEBUG_ASSERT(resolved.has_value());
			[[maybe_unused]] const auto* displaced = modify.place(modify.acquire(*resolved), record.controller, record.placement);
			LIBASSERT_DEBUG_ASSERT(displaced == nullptr);
		};
		std::set<Handle> placed;
		for (const auto& board: snapshot.state.player_boards)
		{
			for (const auto handle: board.selection_order)
			{
				place(handle, snapshot.state.cards.at(handle));
				placed.insert(handle);
			}
		}
		// 场上、牌组以及未记录顺序的旧快照沿用句柄顺序
		// 附属卡跳过普通放置,等所有实例建立后再按宿主记录的顺序恢复引用
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			if (!placed.contains(handle) && domain::zone_of(record.placement) != domain::Zone::OVERLAY)
			{
				place(handle, record);
			}
		}

		// ========================
		// Snapshot::state.player_boards ==> State
		// 必须在`写回每张卡的运行时状态`之前,否则其正确的移动状态会因`modify.move_to_deck_top`被覆盖
		// ========================

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			const auto& player_board = snapshot.state.player_boards[std::to_underlying(player)];

			// 生命值
			modify.set_life_points(player, player_board.life_points);

			// 卡组顺序
			for (const auto handle: player_board.deck_zones)
			{
				const auto resolved = handles_.resolve(handle);
				LIBASSERT_DEBUG_ASSERT(resolved.has_value());

				modify.move_to_deck_top(modify.acquire(*resolved), {domain::Reason::RULE});
			}
		}

		// ========================
		// Snapshot::state.cards ==> State + HandleTable
		// ========================

		// 写回每张卡的运行时状态
		for (const auto& [handle, record]: snapshot.state.cards)
		{
			const auto resolved = handles_.resolve(handle);
			LIBASSERT_DEBUG_ASSERT(resolved.has_value());

			state::CardState card_state
			{
					.code = record.code,
					.owner = record.owner,
					.controller = record.controller,
					.placement = record.placement,
					.permanent_flags = record.permanent_flags,
					.turn_flags = record.turn_flags,
					.overlays = {},
					.generation = record.generation,
					.move_provenance =
					{
							.controller = record.move_provenance.controller,
							.reason = record.move_provenance.reason,
							.turn_id = record.move_provenance.turn_id,
							.placement = record.move_provenance.placement,
							.effect = record.move_provenance.effect,
					},
					.summon_record =
					{
							.controller = record.summon_record.controller,
							.method = record.summon_record.method,
							.turn_id = record.summon_record.turn_id,
							.from = record.summon_record.from,
							.materials = {},
					},
					.script_states = [&]() noexcept -> state::ScriptStatePerCardList
					{
						state::ScriptStatePerCardList result{};
						result.reserve(record.script_states.size());

						for (const auto& [key, lifetime, payload]: record.script_states)
						{
							std::visit(
								utility::Overloaded
								{
										[&](const Snapshot::CardState::ScriptStatePerCard::value_type& value) noexcept -> void
										{
											result.emplace_back(key, lifetime, value);
										},
										[&](const Handle& target) noexcept -> void
										{
											const auto reference = handles_.resolve(target);
											LIBASSERT_DEBUG_ASSERT(reference.has_value());

											result.emplace_back(key, lifetime, *reference);
										},
										[]([[maybe_unused]] const auto& unhandled) noexcept -> void
										{
											std::unreachable();
										}
								},
								payload
							);
						}

						return result;
					}(),
					.effect_uses = record.effect_uses,
			};

			for (const auto overlay: record.overlays)
			{
				const auto reference = handles_.resolve(overlay);
				LIBASSERT_DEBUG_ASSERT(reference.has_value());

				card_state.overlays.push_back(*reference);
			}

			for (const auto material: record.summon_record.materials)
			{
				const auto reference = handles_.resolve(material);
				LIBASSERT_DEBUG_ASSERT(reference.has_value());

				card_state.summon_record.materials.push_back(*reference);
			}

			modify.restore(modify.acquire(*resolved), std::move(card_state));
		}

		// ========================
		// Snapshot::state.hidden_data + Snapshot::state.player_states + Snapshot::state.lingering_modifiers  ==> State
		// ========================

		{
			auto lingering_modifiers =
					snapshot.state.lingering_modifiers |
					std::views::transform(
						[&](const Snapshot::State::LingeringModifier& modifier) noexcept -> state::LingeringModifier
						{
							const auto source = handles_.resolve(modifier.source);
							const auto target = handles_.resolve(modifier.target);
							LIBASSERT_DEBUG_ASSERT(source.has_value() && target.has_value());

							return
							{
									.source = *source,
									.target = *target,
									.primitive = modifier.primitive,
									.lifetime = modifier.lifetime,
									.args = modifier.args
							};
						}
					) |
					std::ranges::to<state::LingeringModifierList>();

			modify.restore(snapshot.turn_id, snapshot.state.hidden_data, snapshot.state.player_states, std::move(lingering_modifiers));
		}

		// ========================
		// 收尾
		// ========================

		// 连锁/优先权/进行中攻击/当前窗口都不进入快照:恢复后一律清空
		chain_window_.reset();
		pending_attack_ = nullptr;
		current_windows_.clear();

		initialized_ = true;

		return {};
	}
}
