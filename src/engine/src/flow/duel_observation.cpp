#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>

#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}
	}

	auto Duel::projection() const noexcept -> Projection
	{
		const state::Query query{state_};

		Projection projection
		{
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.counts = {},
				.visible = {},
				.hash = 14695981039346656037ull,
		};

		constexpr std::array tracked_zones
		{
				domain::Zone::DECK,
				domain::Zone::EXTRA_DECK,
				domain::Zone::HAND,
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
				domain::Zone::GRAVEYARD,
				domain::Zone::BANISHED,
		};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto zone: tracked_zones)
			{
				projection.counts.emplace_back(
					Projection::ZoneCount
					{
							.player = player,
							.zone = zone,
							.count = query.count_zone_card(player, zone),
					}
				);
			}
		}

		// 按实例句柄记录场上位置
		for (const auto card: query.collect_zones_card(domain::field_zones))
		{
			const auto& instance = card.get();

			// 未登记的实例不该存在(创建与恢复都为每张实例分配handle);出现即内部错误
			const auto handle = handles_.handle_of(card);
			LIBASSERT_DEBUG_ASSERT(handle.has_value());
			if (!handle.has_value())
			{
				continue;
			}

			projection.visible.emplace_back(
				Projection::VisibleCard
				{
						.handle = *handle,
						.zone = state::zone_of(instance),
						.controller = instance.controller(),
						.column = domain::column_of(instance.placement()),
						.position = domain::position_of(instance.placement()),
				}
			);
		}

		// 指纹:可见卡按handle排序后再混入,保证与遍历顺序无关
		std::ranges::sort(projection.visible, {}, &Projection::VisibleCard::handle);

		auto hash = projection.hash;
		hash = mix(hash, std::to_underlying(projection.turn_id));
		hash = mix(hash, std::to_underlying(projection.turn_player));
		hash = mix(hash, std::to_underlying(projection.phase));

		for (const auto& count: projection.counts)
		{
			hash = mix(hash, std::to_underlying(count.player));
			hash = mix(hash, std::to_underlying(count.zone));
			hash = mix(hash, static_cast<std::uint64_t>(count.count));
		}

		for (const auto& card: projection.visible)
		{
			hash = mix(hash, static_cast<std::uint64_t>(card.handle.raw()));
			hash = mix(hash, std::to_underlying(card.zone));
			hash = mix(hash, std::to_underlying(card.controller));
			hash = mix(hash, static_cast<std::uint64_t>(card.column.has_value() ? std::to_underlying(*card.column) + 1 : 0));
			hash = mix(hash, static_cast<std::uint64_t>(card.position.has_value() ? std::to_underlying(*card.position) + 1 : 0));
		}

		projection.hash = hash;

		return projection;
	}

	auto Duel::hash() const noexcept -> std::uint64_t
	{
		constexpr std::uint64_t prime = 1099511628211ull;

		auto result = state_.hash();

		const auto mix = [&result](const std::uint64_t value) noexcept -> void
		{
			result ^= value;
			result *= prime;
		};

		// 卡牌身份用Handle:快照恢复后逐值不变,不会因为实例地址变化而假性失步
		const auto mix_card = [this, &mix](const std::optional<state::reference_slot_type>& card) noexcept -> void
		{
			const auto handle = card.has_value() ? handles_.handle_of(*card) : std::nullopt;

			mix(handle.has_value() ? static_cast<std::uint64_t>(handle->raw()) + 1 : 0);
		};

		// 卡密相同的实例也可有不同的素材关系,恢复后以本局句柄核对
		for (const auto& [handle, card]: handles_.entries())
		{
			const auto& materials = card.get().summon_record().materials;
			const auto& overlays = card.get().overlays();

			if (!materials.empty() || !overlays.empty())
			{
				mix(handle.raw());

				mix(materials.size());
				for (const auto material: materials)
				{
					mix_card(material);
				}

				mix(overlays.size());
				for (const auto overlay: overlays)
				{
					mix_card(overlay);
				}
			}
		}

		// ---- 回合与阶段 ----
		mix(static_cast<std::uint64_t>(turn_.turn_id()));
		mix(static_cast<std::uint64_t>(turn_.turn_player()));
		mix(static_cast<std::uint64_t>(turn_.phase()));
		mix(turn_state_.normal_summoned ? 1ull : 0ull);
		for (const auto& codes: turn_state_.limited_special_summons)
		{
			mix(codes.size());
			for (const auto code: codes)
			{
				mix(static_cast<std::uint64_t>(code));
			}
		}

		// ---- 战斗步骤 ----
		mix(static_cast<std::uint64_t>(battle_.battle_step()));
		mix(static_cast<std::uint64_t>(battle_.is_in_damage_step() ? battle_.damage_step() : domain::DamageStep::START));

		// ---- 连锁 & 优先权窗口 ----
		if (chain_window_.has_value())
		{
			mix(1);

			const auto& chain = chain_window_->chain.get();
			const auto& priority = chain_window_->priority;

			mix(static_cast<std::uint64_t>(chain.size()));
			for (const auto& link: chain)
			{
				mix(static_cast<std::uint64_t>(link.controller()));
				mix(static_cast<std::uint64_t>(link.speed()));
				mix(static_cast<std::uint64_t>(link.effect_ref().code));
				mix(static_cast<std::uint64_t>(link.effect_ref().index));
				mix(link.activation_negated() ? 1ull : 0ull);
				mix(link.effect_negated() ? 1ull : 0ull);
				mix(link.source_relation().related() ? 1ull : 0ull);
				mix_card(std::optional{link.source()});
			}

			mix(static_cast<std::uint64_t>(priority.holder_player()));
			mix(static_cast<std::uint64_t>(priority.holder()));
			mix(priority.both_passed() ? 1ull : 0ull);
		}
		else
		{
			mix(0);
		}

		// ---- 进行中的攻击 ----
		mix(pending_attack_ != nullptr ? 1ull : 0ull);
		if (pending_attack_ != nullptr)
		{
			mix_card(pending_attack_->attacker.card());
			const auto& attack = pending_attack_->attack;
			mix_card(attack.declared_target);
			mix_card(attack.target);
			mix(static_cast<std::uint64_t>(attack.opponent_monsters));
			mix(attack.negated ? 1ull : 0ull);
		}

		// ---- 当前窗口事件 ----
		mix(static_cast<std::uint64_t>(current_windows_.size()));
		for (const auto& window: current_windows_)
		{
			mix(window.chain_link);
			mix(window.same_batch);
			mix(window.current);
			mix(window.payload.player.has_value() ? static_cast<std::uint64_t>(*window.payload.player) + 1 : 0);
			mix(window.payload.amount.has_value() ? static_cast<std::uint64_t>(*window.payload.amount) : 0);
			mix(window.payload.cards.size());
			for (const auto card: window.payload.cards)
			{
				mix_card(card);
			}
		}

		// ---- 胜负 ----
		mix(outcome_.has_value() ? 1ull : 0ull);
		if (outcome_.has_value())
		{
			mix(outcome_->winner.has_value() ? static_cast<std::uint64_t>(*outcome_->winner) + 1 : 0);
			mix(static_cast<std::uint64_t>(outcome_->reason));
		}

		return result;
	}
}
