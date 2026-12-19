#include <cg/flow/duel.hpp>

#include <algorithm>

#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// 从cards里取k个的全部组合(k很小:上级祭品最多2)
		[[nodiscard]] auto combinations(const state::reference_slots_type& cards, const std::size_t k) noexcept -> std::vector<state::reference_slots_type>
		{
			std::vector<state::reference_slots_type> result{};

			if (k == 0 || cards.size() < k)
			{
				return result;
			}

			std::vector mask(cards.size(), false);
			std::ranges::fill_n(mask.begin(), static_cast<std::ptrdiff_t>(k), true);

			do
			{
				state::reference_slots_type combo{};
				combo.reserve(k);

				for (std::size_t i = 0; i < mask.size(); ++i)
				{
					if (mask[i])
					{
						combo.push_back(cards[i]);
					}
				}

				result.push_back(std::move(combo));
			} while (std::ranges::prev_permutation(mask).found);

			return result;
		}
	}

	auto Duel::record_check(CatalogEntry& entry, const result_type<>& check) noexcept -> void
	{
		entry.available = check.has_value();

		if (!check.has_value())
		{
			entry.reason = check.error().reason;
		}
	}

	auto Duel::catalog_handle_of(const state::reference_slot_type card) const noexcept -> std::optional<Handle>
	{
		const auto handle = handles_.handle_of(card);
		LIBASSERT_DEBUG_ASSERT(handle.has_value());

		return handle;
	}

	auto Duel::expand_advance_phase() const noexcept -> CatalogEntries
	{
		CatalogEntries entries{};

		const auto append = [&](const std::optional<domain::Phase> destination) noexcept -> void
		{
			CatalogEntry entry{.action = AdvancePhaseAction{destination}, .available = false, .reason = std::nullopt};
			record_check(entry, can_advance_phase(destination));
			entries.push_back(std::move(entry));
		};

		if (turn_.phase() == domain::Phase::END)
		{
			append(std::nullopt);
		}
		for (const auto destination: turn_.next_phases())
		{
			append(destination);
		}

		return entries;
	}

	auto Duel::expand_summon_like(const bool setting) const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		const auto& resolver = executor_.state_resolver();
		const auto own_monsters = query.collect_zones_card(turn_.turn_player(), domain::monster_zones);
		const auto enemy_monsters = query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones);

		CatalogEntries entries{};
		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::HAND))
		{
			// 非怪兽手牌没有落点可枚举
			if (!resolver.origin_is_monster_card(card))
			{
				continue;
			}

			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
			{
				continue;
			}

			// 每种召唤要求给出各自的祭品候选池
			for (const auto requirement: normal_summon_requirements(card))
			{
				state::reference_slots_type pool{};

				if (requirement.sources.contains(domain::SummonMaterialSource::FIELD))
				{
					pool.append_range(own_monsters);
				}

				if (requirement.sources.contains(domain::SummonMaterialSource::OPPONENT_FIELD))
				{
					pool.append_range(enemy_monsters);
				}

				// 手牌/墓地的祭品暂不枚举(规则少见),需要时再把对应区域加入候选池
				if (requirement.tributes > pool.size())
				{
					continue;
				}

				const auto material_sets =
						requirement.tributes == 0
							? std::vector<state::reference_slots_type>{state::reference_slots_type{}}
							: combinations(pool, requirement.tributes);

				for (const auto& materials: material_sets)
				{
					handles_type tributes{};
					tributes.reserve(materials.size());

					for (const auto material: materials)
					{
						const auto material_handle = catalog_handle_of(material);
						if (!material_handle.has_value())
						{
							tributes.clear();
							break;
						}

						tributes.push_back(*material_handle);
					}

					// 有未登记实例(不该发生):这一组跳过
					if (tributes.size() != materials.size())
					{
						continue;
					}

					for (const auto column: domain::field_columns)
					{
						// 召唤与盖放共用同一套可用性,只差落点形态
						const auto duplicated = std::ranges::any_of(
							entries,
							[&](const CatalogEntry& existing) noexcept -> bool
							{
								return std::visit(
									[&]<typename Action>(const Action& action) noexcept -> bool //
									{
										if constexpr (std::is_same_v<Action, NormalSummonAction> || std::is_same_v<Action, SetSummonAction>)
										{
											return action.card == handle && action.column == column && action.tributes == tributes;
										}
										else
										{
											return false;
										}
									},
									existing.action
								);
							}
						);

						if (duplicated)
						{
							continue;
						}

						CatalogEntry entry
						{
								.action = setting
									          ? CatalogActionPayload{SetSummonAction{.card = *handle, .column = column, .tributes = tributes}}
									          : CatalogActionPayload{NormalSummonAction{.card = *handle, .column = column, .tributes = tributes}},
								.available = false,
								.reason = std::nullopt,
						};

						record_check(
							entry,
							materials.empty()
								? can_normal_summon(card, column)
								: can_tribute_summon(card, column, materials)
						);

						entries.push_back(std::move(entry));
					}
				}
			}
		}

		return entries;
	}

	auto Duel::expand_normal_summon() const noexcept -> CatalogEntries
	{
		return expand_summon_like(false);
	}

	auto Duel::expand_set_summon() const noexcept -> CatalogEntries
	{
		return expand_summon_like(true);
	}

	auto Duel::expand_declare_attack() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto attacker: query.collect_zones_card(turn_.turn_player(), domain::monster_zones))
		{
			// 表侧攻击以外不能宣言攻击
			if (!state::is_face_up_attack(attacker))
			{
				continue;
			}

			const auto handle = catalog_handle_of(attacker);
			if (!handle.has_value())
			{
				continue;
			}

			// 直接攻击:对方空场,或该怪兽可以直接攻击
			{
				CatalogEntry entry
				{
						.action = DeclareAttackAction{.attacker = *handle, .target = std::nullopt},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_declare_direct_attack(attacker));

				entries.push_back(std::move(entry));
			}

			// 可以攻击的怪兽(默认对方场上;效果可扩宽到自己的怪兽)
			for (const auto target: query.collect_zones_card(domain::opponent_of(turn_.turn_player()), domain::monster_zones))
			{
				const auto target_handle = catalog_handle_of(target);
				if (!target_handle.has_value())
				{
					continue;
				}

				CatalogEntry entry
				{
						.action = DeclareAttackAction{.attacker = *handle, .target = target_handle},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_declare_attack(attacker, target));

				entries.push_back(std::move(entry));
			}
		}

		return entries;
	}

	auto Duel::expand_activate() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		// 连锁窗口里由优先权决定谁在发动,否则是回合玩家
		const auto actor = priority_holder().value_or(turn_.turn_player());

		CatalogEntries entries{};
		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = executor_.card_set().find_script(*code);
			if (script == nullptr)
			{
				return;
			}

			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
			{
				return;
			}

			for (const auto& effect: script->effects)
			{
				const auto* activated = std::get_if<dsl::ActivatedEffect>(&effect.body);
				if (activated == nullptr)
				{
					continue;
				}

				// 墓地只列出明确声明的起动效果,不能从墓地发动魔陷卡本身
				const auto proactive =
						state::zone_of(card) == domain::Zone::GRAVEYARD
							? activated->is_graveyard_ignition()
							: std::holds_alternative<dsl::CardActivation>(activated->activation) || std::holds_alternative<dsl::Ignition>(activated->activation);

				const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
				const auto phase_choice =
						trigger != nullptr &&
						trigger->optional &&
						can_start_end_phase_effect() &&
						std::ranges::contains(trigger->spec.sources, current_windows_.front().source);
				if (!proactive && !phase_choice)
				{
					continue;
				}

				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				CatalogEntry entry
				{
						.action = ActivateAction{.card = *handle, .effect = ref},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_activate(card, ref));

				entries.push_back(std::move(entry));
			}
		};

		// 场上四区
		for (const auto card: query.collect_zones_card(actor, domain::field_zones))
		{
			append(card);
		}

		// 手牌里的魔法也可以直接发动
		const auto& resolver = executor_.state_resolver();

		for (const auto card: query.collect_zone_card(actor, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		// 墓地
		for (const auto card: query.collect_zone_card(actor, domain::Zone::GRAVEYARD))
		{
			append(card);
		}

		return entries;
	}

	auto Duel::expand_set_spell_trap() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		const auto& resolver = executor_.state_resolver();
		const auto empty_columns = query.collect_spell_trap_empty_zone(turn_.turn_player());
		const auto field_zone_empty = query.count_zone_card(turn_.turn_player(), domain::Zone::FIELD_SPELL) == 0;

		CatalogEntries entries{};
		const auto append = [&](const state::reference_slot_type card, const domain::Placement placement) noexcept -> void
		{
			const auto handle = catalog_handle_of(card);
			if (!handle.has_value())
			{
				return;
			}

			CatalogEntry entry
			{
					.action = SetSpellTrapAction{.card = *handle, .placement = placement},
					.available = false,
					.reason = std::nullopt,
			};

			record_check(entry, can_set_spell_trap(card, placement));

			entries.push_back(std::move(entry));
		};

		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::HAND))
		{
			const auto is_spell = resolver.origin_is_spell_card(card);
			const auto is_trap = resolver.origin_is_trap_card(card);

			if (!is_spell && !is_trap)
			{
				continue;
			}

			// 场地魔法盖在场地魔法区,其余盖在魔陷列
			if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
			{
				if (field_zone_empty)
				{
					append(card, domain::FieldSpellPlacement{.position = domain::Position::FACE_DOWN_DEFENSE});
				}

				continue;
			}

			for (const auto column: empty_columns)
			{
				append(card, domain::SpellTrapPlacement{.column = column.column, .position = domain::Position::FACE_DOWN_DEFENSE});
			}
		}

		return entries;
	}

	auto Duel::expand_change_position() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto card: query.collect_zones_card(turn_.turn_player(), domain::monster_zones))
		{
			for (const auto position: {domain::Position::FACE_UP_ATTACK, domain::Position::FACE_UP_DEFENSE})
			{
				const auto handle = handles_.handle_of(card);
				if (!handle.has_value())
				{
					continue;
				}

				CatalogEntry entry{.action = ChangePositionAction{.card = *handle, .position = position}, .available = false, .reason = std::nullopt};
				record_check(entry, can_change_position(card, position));

				entries.push_back(std::move(entry));
			}
		}

		return entries;
	}

	auto Duel::expand_flip_summon() const noexcept -> CatalogEntries
	{
		const state::Query query{state_};

		CatalogEntries entries{};
		for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::MONSTER))
		{
			const auto handle = handles_.handle_of(card);
			if (!handle.has_value())
			{
				continue;
			}

			CatalogEntry entry{.action = FlipSummonAction{.card = *handle}, .available = false, .reason = std::nullopt};
			record_check(entry, can_flip_summon(card));

			entries.push_back(std::move(entry));
		}

		return entries;
	}

	auto Duel::catalog() const noexcept -> std::vector<CatalogAction>
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		std::vector<CatalogAction> actions{};

		// 连锁窗口里只能"发动"或放过
		if (chain_window_.has_value())
		{
			return {CatalogAction::ACTIVATE};
		}

		// 总是可以推进阶段
		actions.push_back(CatalogAction::ADVANCE_PHASE);

		if (domain::is_main_phase(turn_.phase()))
		{
			// 主要阶段:出场(通常召唤/反转召唤) → 场上形态 → 发动/盖放
			actions.push_back(CatalogAction::NORMAL_SUMMON);
			actions.push_back(CatalogAction::SET_SUMMON);
			actions.push_back(CatalogAction::FLIP_SUMMON);
			actions.push_back(CatalogAction::CHANGE_POSITION);
			actions.push_back(CatalogAction::ACTIVATE);
			actions.push_back(CatalogAction::SET_SPELL_TRAP);
		}

		if (turn_.phase() == domain::Phase::BATTLE)
		{
			// 战斗阶段可以攻击宣言
			actions.push_back(CatalogAction::DECLARE_ATTACK);
		}

		return actions;
	}

	auto Duel::expand(const CatalogAction action) const noexcept -> CatalogEntries
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		switch (action)
		{
			case CatalogAction::ADVANCE_PHASE:
			{
				return expand_advance_phase();
			}
			case CatalogAction::NORMAL_SUMMON:
			{
				return expand_normal_summon();
			}
			case CatalogAction::SET_SUMMON:
			{
				return expand_set_summon();
			}
			case CatalogAction::DECLARE_ATTACK:
			{
				return expand_declare_attack();
			}
			case CatalogAction::ACTIVATE:
			{
				return expand_activate();
			}
			case CatalogAction::CHANGE_POSITION:
			{
				return expand_change_position();
			}
			case CatalogAction::FLIP_SUMMON:
			{
				return expand_flip_summon();
			}
			case CatalogAction::SET_SPELL_TRAP:
			{
				return expand_set_spell_trap();
			}
		}

		return {};
	}
}
