#include <cg/flow/duel.hpp>

#include <algorithm>
#include <utility>

#include <cg/utility/functional.hpp>
#include <cg/utility/scoped_value.hpp>
#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/movement.hpp>

namespace cg::flow
{
	auto Duel::AttackWindow::interrupted(const domain::Player player, const execution::PendingEventList& events) const noexcept -> bool
	{
		const auto card = attacker.card();
		if (
			!attacker.related() ||
			!state::is_monster_zone(card) ||
			card.get().controller() != player ||
			!state::is_face_up_attack(card) ||
			card.get().cannot_attack()
		)
		{
			return true;
		}

		// 当前可宣言攻击的怪兽均为表侧攻击表示
		// 若本环内先转守备再转回,仅检查最终表示形式会漏判
		return std::ranges::any_of(
			events,
			[card](const execution::PendingEvent& event) noexcept -> bool
			{
				return event.code == domain::EventCode::POSITION_CHANGED && std::ranges::contains(event.payload.cards, card);
			}
		);
	}

	auto Duel::attack_checks(const state::reference_slot_type attacker) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (turn_.phase() != domain::Phase::BATTLE)
		{
			return fail(domain::RejectReason::WRONG_PHASE, "attack requires battle phase");
		}

		if (attacker.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (!domain::monster_zones.contains(state::zone_of(attacker)))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "attacker must be a monster on the field");
		}

		if (!state::is_face_up_attack(attacker))
		{
			return fail(domain::RejectReason::WRONG_POSITION, "attacker must be face-up attack");
		}

		if (attacker.get().has_attacked() || attacker.get().cannot_attack())
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster attacked or cannot attack this turn");
		}

		return {};
	}

	auto Duel::direct_attack_allowed(const state::reference_slot_type attacker, const bool opponent_empty) const noexcept -> bool
	{
		return opponent_empty || executor_.state_resolver().can_attack_directly(attacker);
	}

	auto Duel::resolve_attack(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		state::Modify modify{state_};
		const state::Query query{state_};

		modify.mark_attacked(modify.acquire(attacker));

		AttackWindow window
		{
				.attacker = state::CardRelation{attacker},
				.attack =
				{
						.declared_target = target,
						.target = target,
						.opponent_monsters = query.count_zones_card_controlled(domain::opponent_of(turn_.turn_player()), domain::monster_zones),
				},
		};

		const execution::EventWindow declared{domain::EventCode::ATTACK_DECLARED, attacker};
		utility::ScopedValue pending{pending_attack_, &window};
		auto opened = co_await open_timing({&declared, 1}, FreeChain::OPPONENT);

		if (const auto interrupted = std::exchange(pending_attack_, nullptr) == nullptr;
			!opened || outcome_.has_value() || interrupted || window.attack.negated)
		{
			co_return opened;
		}

		// 攻击已经中止时不再询问卷回
		// 中止或放弃都不撤销已作出的攻击宣言
		auto continued = co_await replay_attack(attacker, window.attack);
		if (!continued)
		{
			co_return std::unexpected{std::move(continued.error())};
		}
		if (!*continued)
		{
			co_return {};
		}

		co_return co_await resolve_battle(attacker, window.attack.target);
	}

	auto Duel::replay_attack(const state::reference_slot_type attacker, PendingAttack& attack) const noexcept -> execution::Task<result_type<bool>>
	{
		// 效果改换对象本身不引起卷回
		// 改换后再次发生的场面变化还需单独跟踪
		if (attack.target != attack.declared_target)
		{
			co_return true;
		}

		const state::Query query{state_};

		const auto opponents = query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones);
		if (opponents.size() == attack.opponent_monsters)
		{
			if (const auto valid = attack.target.has_value() ? std::ranges::contains(opponents, *attack.target) : direct_attack_allowed(attacker, opponents.empty());
				valid)
			{
				co_return true;
			}
		}

		// 空场时仍可放弃,有直击效果时也可以重新选择场上的怪兽
		std::vector<execution::AttackReplayDecision::choice_type> candidates{};
		candidates.reserve(opponents.size() + 2);

		candidates.emplace_back(execution::CancelAttack{});
		if (direct_attack_allowed(attacker, opponents.empty()))
		{
			candidates.emplace_back(execution::DirectAttack{});
		}

		for (const auto opponent: opponents)
		{
			candidates.emplace_back(execution::AttackMonster{opponent});
		}

		const auto index = co_await decisions_.ask<execution::AttackReplayDecision>({.player = attacker.get().controller(), .attacker = attacker, .candidates = candidates});
		if (index >= candidates.size())
		{
			co_return fail(domain::RejectReason::INVALID_TARGET, "replay choice out of range");
		}

		co_return std::visit(
			utility::Overloaded
			{
					[](execution::CancelAttack) noexcept -> bool
					{
						return false;
					},
					[&attack](execution::DirectAttack) noexcept -> bool
					{
						attack.target.reset();
						return true;
					},
					[&attack](const execution::AttackMonster& choice) noexcept -> bool
					{
						attack.target = choice.target;
						return true;
					},
			},
			candidates[index]
		);
	}

	auto Duel::resolve_battle(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		battle_ = {};

		// 战斗步骤:开始 -> 战斗 -> 伤害 -> 结束,每段各开时点
		while (true)
		{
			const auto step = battle_.battle_step();

			if (step == domain::BattleStep::DAMAGE)
			{
				if (auto resolved = co_await resolve_damage_steps(attacker, target);
					!resolved)
				{
					co_return resolved;
				}
			}
			else
			{
				const execution::EventWindow window{dsl::PeriodRef{step}, attacker};

				if (auto opened = co_await open_timing({&window, 1});
					!opened)
				{
					co_return opened;
				}
			}

			if (outcome_.has_value() || !battle_.advance_battle_step())
			{
				co_return {};
			}
		}
	}

	auto Duel::resolve_damage_steps(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>
	{
		std::optional<state::CardRelation> flipped{};
		std::vector<state::CardRelation> destroyed{};
		execution::EventWindowList windows{};
		while (true)
		{
			const auto step = battle_.damage_step();

			// 伤害计算前先翻面,双方可以看到守备怪兽
			// 反转诱发要等到伤害计算后
			if (step == domain::DamageStep::BEFORE_CALCULATION && target.has_value() && state::is_monster_zone(*target) && state::is_face_down(*target))
			{
				state::Modify modify{state_};

				if (modify.change_position(modify.acquire(*target), domain::Position::FACE_UP_DEFENSE))
				{
					flipped.emplace(*target);
				}
			}
			if (step == domain::DamageStep::AFTER_CALCULATION && flipped.has_value() && flipped->related())
			{
				windows.emplace_back(domain::EventCode::FLIP, flipped->card());
			}

			// 计算后时点怪兽仍在场上
			// 伤害步骤结束时才送墓,战破和结束时点的诱发一起建链
			if (step == domain::DamageStep::END)
			{
				apply_battle_destruction(destroyed, windows);
			}

			const execution::EventWindow period{dsl::PeriodRef{step}, attacker};
			windows.emplace_back(period);
			windows.group_from(0);

			{
				// 计算后确定战破的怪兽尚未送墓,只在本次响应窗口借用其关联
				const utility::ScopedValue pending{battle_destroyed_, std::span<const state::CardRelation>{destroyed}};
				if (auto opened = co_await open_timing(windows, FreeChain::TURN_PLAYER);
					!opened.has_value() ||
					outcome_.has_value()
				)
				{
					co_return opened;
				}
			}

			windows.clear();
			if (step == domain::DamageStep::PERFORM_CALCULATION)
			{
				// 先确定战斗结果,若未决胜,战斗伤害、反转和伤害计算后的诱发在下一轮一起建链
				destroyed = apply_battle_damage(attacker, target, windows);

				if (settle_life_points())
				{
					co_return {};
				}
			}

			if (outcome_.has_value() || !battle_.advance_damage_step())
			{
				co_return {};
			}
		}
	}

	auto Duel::apply_battle_damage(
		const state::reference_slot_type attacker,
		const std::optional<state::reference_slot_type> target,
		execution::EventWindowList& windows
	) noexcept -> std::vector<state::CardRelation>
	{
		// 伤害计算前任一参战怪兽离场,不再计算这次战斗
		if (!state::is_monster_zone(attacker) || (target.has_value() && !state::is_monster_zone(*target)))
		{
			return {};
		}

		state::Modify modify{state_};

		const auto& resolver = executor_.state_resolver();
		const auto attacker_controller = attacker.get().controller();

		const auto battle_damage = [&](const domain::Player player, const std::underlying_type_t<domain::AttackDefense> damage) noexcept -> void
		{
			// 0伤害不算"受到战斗伤害"
			if (damage <= 0)
			{
				return;
			}

			modify.change_life_points(player, -damage);

			windows.emplace_back(domain::EventCode::BATTLE_DAMAGE, attacker, player, damage);
		};

		const auto attacker_attack = resolver.effective_monster_attack(attacker);
		if (!attacker_attack.has_value())
		{
			return {};
		}

		// 直接攻击:攻击力为 0 时不产生战斗伤害
		if (!target.has_value())
		{
			battle_damage(domain::opponent_of(attacker_controller), *attacker_attack);

			return {};
		}

		std::vector<state::CardRelation> destroyed{};
		const auto mark_destroyed = [&](const state::reference_slot_type card) noexcept -> void
		{
			if (!resolver.effective_contains_protection(card, domain::Protection::BATTLE))
			{
				destroyed.emplace_back(card);
			}
		};

		const auto& defender = target->get();
		const auto defender_in_attack = state::is_attack(defender);
		const auto value = defender_in_attack ? resolver.effective_monster_attack(defender) : resolver.effective_monster_defense(defender);
		if (!value.has_value())
		{
			return destroyed;
		}

		const auto defender_value = *value;

		// 攻击力低:攻击方受差值伤害
		if (*attacker_attack < defender_value)
		{
			if (defender_in_attack)
			{
				mark_destroyed(attacker);
			}
			battle_damage(attacker_controller, defender_value - *attacker_attack);
		}
		else if (*attacker_attack > defender_value)
		{
			mark_destroyed(*target);
			if (defender_in_attack)
			{
				battle_damage(defender.controller(), *attacker_attack - defender_value);
			}
		}
		else if (defender_in_attack && *attacker_attack != 0)
		{
			// 同攻同时判定,其中一方提供的抗性仍然适用
			// 双方都是0攻时不战破
			mark_destroyed(*target);
			mark_destroyed(attacker);
		}

		return destroyed;
	}

	auto Duel::apply_battle_destruction(const std::span<const state::CardRelation> destroyed, execution::EventWindowList& windows) noexcept -> void
	{
		for (execution::Movement movement{state_, windows};
		     const auto& relation: destroyed)
		{
			const auto card = relation.card();
			if (!relation.related() || !state::is_monster_zone(card))
			{
				continue;
			}

			movement.battle_destroy(card);
		}
	}

	auto Duel::can_declare_direct_attack(const state::reference_slot_type attacker) const noexcept -> result_type<>
	{
		if (auto check = attack_checks(attacker);
			!check)
		{
			return check;
		}

		const state::Query query{state_};

		if (const auto opponent_empty = query.count_zones_card_controlled(domain::opponent_of(turn_.turn_player()), domain::monster_zones) == 0;
			!direct_attack_allowed(attacker, opponent_empty))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "direct attack requires an empty opponent field or a direct-attack effect");
		}

		return {};
	}

	auto Duel::can_declare_attack(const state::reference_slot_type attacker, const state::reference_slot_type target) const noexcept -> result_type<>
	{
		if (auto check = attack_checks(attacker);
			!check)
		{
			return check;
		}

		const state::Query query{state_};

		// 宣言对象必须是对方场上的怪兽(把对象改到自己怪兽身上属于"攻击对象变更")
		if (!std::ranges::contains(query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones), target))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "target must be an opponent monster");
		}

		return {};
	}

	auto Duel::declare_direct_attack(const state::reference_slot_type attacker) noexcept -> result_type<>
	{
		if (auto check = can_declare_direct_attack(attacker);
			!check)
		{
			return check;
		}

		return decisions_.run(resolve_attack(attacker, std::nullopt));
	}

	auto Duel::declare_attack(const state::reference_slot_type attacker, const state::reference_slot_type target) noexcept -> result_type<>
	{
		if (auto check = can_declare_attack(attacker, target);
			!check)
		{
			return check;
		}

		return decisions_.run(resolve_attack(attacker, target));
	}
}
