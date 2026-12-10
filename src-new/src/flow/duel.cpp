#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>
#include <ranges>
#include <set>
#include <sstream>

#include <cg/state/modify.hpp>
#include <cg/state/query.hpp>

#include <cg/utility/enum.hpp>
#include <cg/utility/functional.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	namespace
	{
		// 不能通过通常召唤出场的怪兽子类型(召唤手续另算)
		constexpr utility::EnumMask special_summon_only_subtypes
		{
				domain::CardSubtype::FUSION,
				domain::CardSubtype::RITUAL,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::LINK,
				domain::CardSubtype::TOKEN_MONSTER,
				domain::CardSubtype::TRAP_MONSTER,
		};

		[[nodiscard]] auto is_main_phase(const domain::Phase phase) noexcept -> bool
		{
			return phase == domain::Phase::MAIN_1 || phase == domain::Phase::MAIN_2;
		}

		[[nodiscard]] constexpr auto fail(const domain::RejectReason reason, std::string detail) -> std::unexpected<Rejection>
		{
			return std::unexpected{Rejection{.reason = reason, .detail = std::move(detail)}};
		}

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

		// 把魔陷落点改成表侧(发动时翻面)
		[[nodiscard]] auto face_up(const domain::Placement& placement) noexcept -> domain::Placement
		{
			return std::visit(
				utility::Overloaded
				{
						[](const domain::SpellTrapPlacement& p) noexcept -> domain::Placement
						{
							return domain::SpellTrapPlacement{.column = p.column, .position = domain::Position::FACE_UP_ATTACK};
						},
						[](const domain::FieldSpellPlacement&) noexcept -> domain::Placement
						{
							return domain::FieldSpellPlacement{.position = domain::Position::FACE_UP_ATTACK};
						},
						[](const auto& p) noexcept -> domain::Placement
						{
							return p;
						},
				},
				placement
			);
		}

		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}
	}

	// ================================================================
	// 初始化/回合辅助
	// ================================================================

	auto Duel::build_decks() noexcept -> void
	{
		state::Modify modify{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (const auto code: config_.decks[std::to_underlying(player)])
			{
				auto& card = state_.create_card(player, code);
				handles_.assign(card);

				modify.move_to_deck_top(card, {domain::Reason::RULE});
			}

			modify.shuffle_deck(player, random_);
		}
	}

	auto Duel::draw_initial_hands() noexcept -> void
	{
		state::Modify modify{state_};
		const state::Query query{state_};

		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			for (std::size_t count = 0; count < config_.hand_size; ++count)
			{
				const auto deck = query.collect_zone_card(player, domain::Zone::DECK);
				if (deck.empty())
				{
					break;
				}

				modify.move_to_hand(modify.acquire(deck.front()), {domain::Reason::DRAW}, domain::Position::FACE_DOWN_DEFENSE);
			}
		}
	}

	auto Duel::begin_turn() noexcept -> result_type<>
	{
		state::Modify modify{state_};

		const auto turn_id = turn_.turn_id();

		modify.set_turn_id(turn_id);
		turn_state_ = TurnState{};

		return enter_draw_phase();
	}

	auto Duel::enter_draw_phase() noexcept -> result_type<>
	{
		// 先手第一回合不抽卡
		if (turn_.is_first_turn())
		{
			return {};
		}

		const state::Query query{state_};
		state::Modify modify{state_};

		const auto turn_player = turn_.turn_player();
		const auto turn_opponent_player = domain::opponent_of(turn_player);

		if (query.count_zone_card(turn_player, domain::Zone::DECK) == 0)
		{
			set_winner(turn_opponent_player, domain::WinReason::DECK_OUT);

			return {};
		}

		const auto deck = query.collect_zone_card(turn_player, domain::Zone::DECK);
		modify.move_to_hand(modify.acquire(deck.front()), {domain::Reason::DRAW}, domain::Position::FACE_DOWN_DEFENSE);

		return {};
	}

	// ================================================================
	// ---- 判定/结算辅助 ----
	// ================================================================

	auto Duel::has_attacked(const state::reference_slot_type card) const noexcept -> bool
	{
		const auto turn_id = turn_.turn_id();

		return card.get().has_attacked(turn_id);
	}

	auto Duel::field_monsters(const domain::Player player) const noexcept -> state::reference_slots_type
	{
		constexpr utility::EnumMask zones{domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER};

		const state::Query query{state_};

		return query.collect_zones_card(player, zones);
	}

	auto Duel::normal_summon_checks(const state::reference_slot_type card, const domain::MonsterPlacement placement) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "summon requires main phase");
		}

		if (turn_state_.normal_summoned)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "already normal summoned this turn");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (state::zone_of(card) != domain::Zone::HAND)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "summon requires a card in hand");
		}

		const auto& resolver = interpreter_.state_resolver();

		if (!resolver.origin_is_monster_card(card))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "not a monster");
		}

		if (const auto subtypes = resolver.card_subtypes(card);
			!subtypes.intersect(special_summon_only_subtypes).empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster cannot be normal summoned");
		}

		const state::Query query{state_};

		if (const domain::MonsterLocation location{.column = placement.column};
			!query.is_location_empty(turn_.turn_player(), location))
		{
			return fail(domain::RejectReason::ZONE_OCCUPIED, "monster zone occupied");
		}

		return {};
	}

	auto Duel::tribute_source_of(const state::reference_slot_type card) const noexcept -> std::optional<domain::SummonMaterialSource>
	{
		const auto zone = state::zone_of(card);
		const auto controller = card.get().controller();

		if (zone == domain::Zone::MONSTER || zone == domain::Zone::EXTRA_MONSTER)
		{
			return controller == turn_.turn_player()
				       ? domain::SummonMaterialSource::FIELD
				       : domain::SummonMaterialSource::OPPONENT_FIELD;
		}

		if (zone == domain::Zone::HAND)
		{
			return domain::SummonMaterialSource::HAND;
		}

		if (zone == domain::Zone::GRAVEYARD)
		{
			return domain::SummonMaterialSource::GRAVEYARD;
		}

		return std::nullopt;
	}

	auto Duel::spell_activation_placement(const state::reference_slot_type card) const noexcept -> std::optional<domain::Placement>
	{
		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto player = turn_.turn_player();

		// 场地魔法:进场地魔法区(被占用时的顶替规则暂未实现)
		if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
		{
			if (query.count_zone_card(player, domain::Zone::FIELD_SPELL) != 0)
			{
				return std::nullopt;
			}

			return domain::Placement{domain::FieldSpellPlacement{.position = domain::Position::FACE_UP_ATTACK}};
		}

		// 其它魔法:第一个空的魔陷列
		// 列由引擎挑第一个空位,玩家选列等有卡真的依赖列时再做
		const auto empty = query.collect_spell_trap_empty_zone(player);
		if (empty.empty())
		{
			return std::nullopt;
		}

		return domain::Placement{domain::SpellTrapPlacement{.column = empty.front().column, .position = domain::Position::FACE_UP_ATTACK}};
	}

	auto Duel::resolves_to_graveyard(const state::reference_slot_type card) const noexcept -> bool
	{
		const auto& resolver = interpreter_.state_resolver();
		const auto subtypes = resolver.card_subtypes(card);

		// 通常魔法/速攻魔法:使用后送墓;永续/装备/场地留场
		if (resolver.origin_is_spell_card(card))
		{
			constexpr utility::EnumMask one_shot
			{
					domain::CardSubtype::NORMAL,
					domain::CardSubtype::QUICK_PLAY,
			};

			return !subtypes.intersect(one_shot).empty();
		}

		// 陷阱:永续以外的(通常/反击)送墓
		if (resolver.origin_is_trap_card(card))
		{
			return !subtypes.contains(domain::CardSubtype::CONTINUOUS);
		}

		return false;
	}

	auto Duel::activatable_effects(const domain::Player player) const noexcept -> std::vector<execution::ChainChoice>
	{
		constexpr utility::EnumMask zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		const state::Query query{state_};

		const auto& resolver = interpreter_.state_resolver();

		std::vector<execution::ChainChoice> choices{};

		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = interpreter_.card_set().find_script(*code);
			if (script == nullptr)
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

				// 主动发动:卡的发动/启动效果/诱发即时(Quick)
				const auto proactive = std::visit(
					utility::Overloaded
					{
							[](const dsl::CardActivation&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Ignition&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Quick&) noexcept -> bool
							{
								return true;
							},
							[](const auto&) noexcept -> bool
							{
								return false;
							},
					},
					activated->activation
				);

				if (!proactive)
				{
					continue;
				}

				const dsl::EffectRef ref{.code = *code, .index = effect.index};

				choices.push_back(
					execution::ChainChoice
					{
							.source = card,
							.effect = ref,
							.speed = effect_speed(card, ref),
					}
				);
			}
		};

		for (const auto card: query.collect_zones_card(player, zones))
		{
			append(card);
		}

		// 手牌里的魔法(卡的发动)
		for (const auto card: query.collect_zone_card(player, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		return choices;
	}

	auto Duel::chain_candidates(const domain::Player player) const noexcept -> std::vector<execution::ChainChoice>
	{
		const auto effects = activatable_effects(player);
		return
				effects |
				std::views::filter(
					[this](const execution::ChainChoice& choice) noexcept -> bool
					{
						return can_activate(choice.source, choice.effect).has_value();
					}
				) |
				std::ranges::to<std::vector<execution::ChainChoice>>();
	}

	auto Duel::append_chain_link(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect cannot be activated");
		}

		// 手牌发动的魔法:先落场
		if (state::zone_of(source) == domain::Zone::HAND)
		{
			const auto placement = spell_activation_placement(source);
			if (!placement.has_value())
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}

			state::Modify modify{state_};
			modify.place(modify.acquire(source), *placement);
		}

		execution::Context context{turn_.turn_player(), source};
		if (!interpreter_.activate(*activated, context))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation failed");
		}

		chain_.push_back(
			execution::ChainLink
			{
					source.get().controller(),
					effect_speed(source, effect),
					source,
					effect,
					std::move(context),
			}
		);

		return {};
	}

	auto Duel::run_chain_window() noexcept -> result_type<>
	{
		const auto turn_player = turn_.turn_player();
		const auto opponent = domain::opponent_of(turn_player);

		auto passes = 0;

		while (passes < 2 && chain_.size() < execution::ChainDecision::max_length)
		{
			const auto player = chain_.size() % 2 == 1 ? opponent : turn_player;

			chain_priority_ = player;

			const auto candidates = chain_candidates(player);

			const auto chosen = selector_.get().choose_chain(
				execution::ChainDecision
				{
						.player = player,
						.length = static_cast<execution::ChainDecision::size_type>(chain_.size() - 1),
						.speed = chain_.back().speed(),
						.candidates = candidates,
				}
			);

			if (!chosen.has_value() || *chosen >= candidates.size())
			{
				passes += 1;
				continue;
			}

			passes = 0;

			if (auto opened = append_chain_link(candidates[*chosen].source, candidates[*chosen].effect);
				!opened)
			{
				return opened;
			}
		}

		return {};
	}

	auto Duel::settle_chain() noexcept -> result_type<>
	{
		// 逆序结算整条连锁
		std::ignore = interpreter_.resolve(chain_);

		// 各链环结算产生的事件
		auto windows = chain_.collect_event_windows();

		// 结算产生的待执行动作:结算完再逐个开窗口
		const auto actions = chain_.collect_actions();

		perform_pending_actions(actions, windows);

		// 使用后的魔陷送墓(永续/装备/场地留场)
		for (const auto& link: chain_)
		{
			const auto card = link.source();

			if (!resolves_to_graveyard(card) || state::zone_of(card) == domain::Zone::GRAVEYARD)
			{
				continue;
			}

			state::Modify modify{state_};
			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::RULE});

			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		}

		if (settle_life_points())
		{
			return {};
		}

		return open_timing(windows);
	}

	auto Duel::perform_pending_actions(const std::span<const execution::PendingAction> actions, std::vector<execution::EventWindow>& windows) noexcept -> void
	{
		for (const auto& action: actions)
		{
			std::visit(
				utility::Overloaded
				{
						[&](const execution::AdditionalNormalSummonRequestAction& request) noexcept -> void
						{
							perform_normal_summon_request(request, windows);
						},
				},
				action
			);
		}
	}

	auto Duel::perform_normal_summon_request(const execution::AdditionalNormalSummonRequestAction& request, std::vector<execution::EventWindow>& windows) noexcept -> void
	{
		const auto& resolver = interpreter_.state_resolver();
		const state::Query query{state_};

		// 候选:还在手牌、属于该玩家、可通常召唤、且不需要祭品的怪兽
		// (上级召唤/额外卡组召唤等暂不在授予范围内)
		execution::Group candidates{};

		for (const auto card: request.candidates)
		{
			if (state::zone_of(card) != domain::Zone::HAND)
			{
				continue;
			}

			if (card.get().controller() != request.player)
			{
				continue;
			}

			if (!resolver.origin_is_monster_card(card))
			{
				continue;
			}

			if (const auto subtypes = resolver.card_subtypes(card);
				!subtypes.intersect(special_summon_only_subtypes).empty())
			{
				continue;
			}

			if (resolver.origin_level(card) >= 5)
			{
				continue;
			}

			candidates.push_back(card);
		}

		if (candidates.empty())
		{
			return;
		}

		// 可以召唤,也可以不召唤
		const auto selected = selector_.get().select_cards(request.player, candidates, 0, 1);
		if (selected.empty())
		{
			return;
		}

		const auto card = *selected.begin();
		const auto zones = query.collect_monster_empty_zone(request.player);
		if (zones.empty())
		{
			return;
		}

		const auto from = card.get().placement();
		const auto subtypes = resolver.card_subtypes(card);

		state::Modify modify{state_};

		modify.place(modify.acquire(card), request.player, domain::MonsterPlacement{.column = zones.front().column, .position = domain::Position::FACE_UP_ATTACK});
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			request.player,
			domain::SummonMethod::NORMAL,
			from,
			{}
		);

		// 占不占本回合的召唤权由效果决定
		if (request.consume_turn_limit)
		{
			turn_state_.normal_summoned = true;
		}

		windows.emplace_back(domain::EventCode::NORMAL_SUMMON_SUCCESS, card);
	}

	auto Duel::resolve_battle(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> result_type<>
	{
		state::Modify modify{state_};

		const auto& resolver = interpreter_.state_resolver();
		const auto turn_player = turn_.turn_player();
		const auto turn_opponent_player = domain::opponent_of(turn_player);

		std::vector<execution::EventWindow> windows{};

		// 战斗破坏:送去墓地并记录事件(由本层产生,并入同一时点)
		const auto destroy = [&](const state::reference_slot_type card) noexcept -> void
		{
			modify.move_to_graveyard(modify.acquire(card), {domain::Reason::BATTLE, domain::Reason::BATTLE_DESTROY});

			windows.emplace_back(domain::EventCode::BATTLE_DESTROYED, card);
			windows.emplace_back(domain::EventCode::DESTROYED, card);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, card);
		};

		// 直接攻击
		if (!target.has_value())
		{
			const auto damage = resolver.attack(attacker.get());

			modify.change_life_points(turn_opponent_player, -damage);
			windows.emplace_back(domain::EventCode::BATTLE_DAMAGE, attacker, turn_opponent_player, damage);
		}
		else
		{
			const auto& defender = target->get();
			const auto attacker_attack = resolver.attack(attacker.get());
			const auto defense = state::is_attack(defender) ? resolver.attack(defender) : resolver.defense(defender);

			if (attacker_attack > defense)
			{
				const auto damage = attacker_attack - defense;

				destroy(*target);

				modify.change_life_points(turn_opponent_player, -damage);
				windows.emplace_back(domain::EventCode::BATTLE_DAMAGE, attacker, turn_opponent_player, damage);
			}
			else if (attacker_attack < defense)
			{
				const auto damage = defense - attacker_attack;

				destroy(attacker);

				modify.change_life_points(turn_.turn_player(), -damage);
				windows.emplace_back(domain::EventCode::BATTLE_DAMAGE, attacker, turn_opponent_player, damage);
			}
			else
			{
				// 同归于尽
				destroy(*target);
				destroy(attacker);
			}
		}

		if (settle_life_points())
		{
			return {};
		}

		return open_timing(windows);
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

	auto Duel::expand_advance_phase() const noexcept -> std::vector<CatalogEntry>
	{
		std::vector<CatalogEntry> entries{};

		CatalogEntry entry{.action = AdvancePhaseAction{}, .available = false, .reason = std::nullopt};
		record_check(entry, can_advance_phase());

		entries.push_back(std::move(entry));

		return entries;
	}

	auto Duel::expand_normal_summon() const noexcept -> std::vector<CatalogEntry>
	{
		std::vector<CatalogEntry> entries{};

		const state::Query query{state_};

		constexpr std::array columns
		{
				domain::FieldColumn::C1,
				domain::FieldColumn::C2,
				domain::FieldColumn::C3,
				domain::FieldColumn::C4,
				domain::FieldColumn::C5,
		};

		// 召唤 = 表侧攻击;盖放 = 里侧守备
		constexpr std::array positions
		{
				domain::Position::FACE_UP_ATTACK,
				domain::Position::FACE_DOWN_DEFENSE,
		};

		const auto& resolver = interpreter_.state_resolver();
		const auto own_monsters = field_monsters(turn_.turn_player());
		const auto enemy_monsters = field_monsters(domain::opponent_of(turn_.turn_player()));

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
					std::vector<Handle> tributes{};
					tributes.reserve(materials.size());

					for (const auto material: materials)
					{
						const auto material_handle = catalog_handle_of(material);
						if (!material_handle.has_value())
						{
							tributes.clear();
						}

						tributes.push_back(*material_handle);
					}

					// 有未登记实例(不该发生):这一组跳过
					if (tributes.size() != materials.size())
					{
						continue;
					}

					for (const auto column: columns)
					{
						for (const auto position: positions)
						{
							const domain::MonsterPlacement placement{.column = column, .position = position};

							// 同一组祭品可能被多种形式覆盖,只出一条
							const auto duplicated = std::ranges::any_of(
								entries,
								[&](const CatalogEntry& existing) noexcept -> bool
								{
									const auto* summon = std::get_if<NormalSummonAction>(&existing.action);

									return
											summon != nullptr &&
											summon->card == handle &&
											summon->placement == placement &&
											summon->tributes == tributes;
								}
							);

							if (duplicated)
							{
								continue;
							}

							CatalogEntry entry
							{
									.action = NormalSummonAction{.card = *handle, .placement = placement, .tributes = tributes},
									.available = false,
									.reason = std::nullopt,
							};

							record_check(
								entry,
								materials.empty()
									? can_normal_summon(card, placement)
									: can_tribute_summon(card, placement, materials)
							);

							entries.push_back(std::move(entry));
						}
					}
				}
			}
		}


		return entries;
	}

	auto Duel::expand_declare_attack() const noexcept -> std::vector<CatalogEntry>
	{
		std::vector<CatalogEntry> entries{};

		const auto targets = field_monsters(domain::opponent_of(turn_.turn_player()));

		for (const auto attacker: field_monsters(turn_.turn_player()))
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

			// 直接攻击(对方场上无怪兽才可行,由判定给理由)
			{
				CatalogEntry entry
				{
						.action = DeclareAttackAction{.attacker = *handle, .target = std::nullopt},
						.available = false,
						.reason = std::nullopt,
				};

				record_check(entry, can_declare_attack(attacker, std::nullopt));

				entries.push_back(std::move(entry));
			}

			for (const auto target: targets)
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

	auto Duel::expand_activate() const noexcept -> std::vector<CatalogEntry>
	{
		const state::Query query{state_};

		std::vector<CatalogEntry> entries{};

		// 连锁窗口里由优先权决定谁在发动,否则是回合玩家
		const auto actor = chain_priority_.value_or(turn_.turn_player());

		constexpr utility::EnumMask zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		const auto append = [&](const state::reference_slot_type card) noexcept -> void
		{
			const auto code = card.get().code();
			if (!code.has_value())
			{
				return;
			}

			const auto* script = interpreter_.card_set().find_script(*code);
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

				// 只有主动发动(卡的发动/启动效果)进目录;诱发效果等时点
				const auto proactive = std::visit(
					utility::Overloaded
					{
							[](const dsl::CardActivation&) noexcept -> bool
							{
								return true;
							},
							[](const dsl::Ignition&) noexcept -> bool
							{
								return true;
							},
							[](const auto&) noexcept -> bool
							{
								return false;
							},
					},
					activated->activation
				);

				if (!proactive)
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
		for (const auto card: query.collect_zones_card(actor, zones))
		{
			append(card);
		}

		// 手牌里的魔法也可以直接发动
		const auto& resolver = interpreter_.state_resolver();

		for (const auto card: query.collect_zone_card(actor, domain::Zone::HAND))
		{
			if (resolver.origin_is_spell_card(card))
			{
				append(card);
			}
		}

		return entries;
	}

	auto Duel::expand_set_spell_trap() const noexcept -> std::vector<CatalogEntry>
	{
		const state::Query query{state_};

		std::vector<CatalogEntry> entries{};

		const auto& resolver = interpreter_.state_resolver();
		const auto empty_columns = query.collect_spell_trap_empty_zone(turn_.turn_player());
		const auto field_zone_empty = query.count_zone_card(turn_.turn_player(), domain::Zone::FIELD_SPELL) == 0;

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

	auto Duel::open_timing(const std::span<const execution::EventWindow> windows) const noexcept -> result_type<>
	{
		return timing_.open(windows, turn_.turn_player());
	}

	auto Duel::settle_life_points() noexcept -> bool
	{
		const state::Query query{state_};

		if (query.life_points(domain::Player::FIRST) <= 0)
		{
			set_winner(domain::Player::SECOND, domain::WinReason::LIFE_POINTS);

			return true;
		}

		if (query.life_points(domain::Player::SECOND) <= 0)
		{
			set_winner(domain::Player::FIRST, domain::WinReason::LIFE_POINTS);

			return true;
		}

		return false;
	}

	auto Duel::set_winner(const domain::Player winner, const domain::WinReason reason) noexcept -> void
	{
		outcome_ = Outcome{.winner = winner, .reason = reason};
	}

	Duel::Duel(content::CardSet cards, execution::Selector& selector, DuelConfig config)
		: config_{std::move(config)},
		  state_{},
		  random_{config_.seed},
		  selector_{selector},
		  interpreter_{state_, random_, selector_},
		  handles_{},
		  turn_{config_.first},
		  timing_{interpreter_, selector_},
		  turn_state_{},
		  outcome_{std::nullopt},
		  initialized_{false}
	{
		interpreter_.set_card_set(std::move(cards));
	}

	// ================================================================
	// 初始化
	// ================================================================

	auto Duel::initialize() noexcept -> result_type<>
	{
		if (initialized_)
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "duel already initialized");
		}

		build_decks();
		draw_initial_hands();

		state::Modify modify{state_};

		modify.set_life_points(domain::Player::FIRST, config_.life_points);
		modify.set_life_points(domain::Player::SECOND, config_.life_points);

		initialized_ = true;

		return begin_turn();
	}

	auto Duel::initialized() const noexcept -> bool
	{
		return initialized_;
	}

	// ================================================================
	// 查询
	// ================================================================

	auto Duel::state() const noexcept -> const state::State&
	{
		return state_;
	}

	auto Duel::handles() const noexcept -> const HandleTable&
	{
		return handles_;
	}

	auto Duel::turn() const noexcept -> const Turn&
	{
		return turn_;
	}

	auto Duel::outcome() const noexcept -> const std::optional<Outcome>&
	{
		return outcome_;
	}

	auto Duel::projection(const domain::Player viewer) const noexcept -> Projection
	{
		std::ignore = viewer;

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

		// 场上可见卡:位置公开(卡密是否公开由viewer决定,最小切片不区分)
		constexpr utility::EnumMask field_zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		for (const auto card: query.collect_zones_card(field_zones))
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

	auto Duel::effect_speed(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> domain::EffectSpeed
	{
		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return domain::EffectSpeed::NONE;
		}

		const auto& resolver = interpreter_.state_resolver();
		const auto origin_kind = resolver.origin_kind(source);
		const auto subtypes = resolver.card_subtypes(source);

		return dsl::speed_of(origin_kind, subtypes, activated->activation);
	}

	auto Duel::chain() const noexcept -> const execution::Chain&
	{
		return chain_;
	}

	// ================================================================
	// 判定
	// ================================================================

	auto Duel::normal_summon_requirements(const state::reference_slot_type card) const noexcept -> std::vector<NormalSummonRequirement>
	{
		const auto& resolver = interpreter_.state_resolver();

		// 规则基线:原本等级(5-6一只,7以上两只),祭品来自自己场上
		const auto level = resolver.origin_level(card);

		std::size_t baseline = 0;
		if (level >= 7)
		{
			baseline = 2;
		}
		else if (level >= 5)
		{
			baseline = 1;
		}

		constexpr utility::EnumMask baseline_sources{domain::SummonMaterialSource::FIELD};

		// 效果放宽:这张卡脚本里的normal_summon_permission
		// - 给了 tributes = 多一种祭品数;只给 sources = 拓宽所有要求的来源
		std::vector tributes{baseline};
		auto sources = baseline_sources;

		const auto collect = [&](const dsl::NormalSummonPermission& permission) noexcept -> void
		{
			sources.unite_with(permission.sources);

			if (!permission.tributes.has_value())
			{
				return;
			}

			if (const auto count = static_cast<std::size_t>(*permission.tributes);
				!std::ranges::contains(tributes, count))
			{
				tributes.push_back(count);
			}
		};

		const auto code = card.get().code();
		const auto* script = code.has_value() ? interpreter_.card_set().find_script(*code) : nullptr;

		if (script != nullptr)
		{
			for (const auto& effect: script->effects)
			{
				const auto* permission = std::get_if<dsl::NormalSummonPermission>(&effect.body);
				if (permission == nullptr)
				{
					continue;
				}

				if (permission->condition.has_value())
				{
					execution::Context context{turn_.turn_player(), card};

					const auto value = interpreter_.evaluate(*permission->condition, context);
					if (!value.has_value())
					{
						// 求不出来 = 条件不成立(判定侧保守)
						continue;
					}

					const auto* satisfied = std::get_if<execution::Boolean>(&*value);
					if (satisfied == nullptr || !static_cast<bool>(*satisfied))
					{
						continue;
					}
				}

				collect(*permission);
			}
		}

		return
				tributes |
				std::views::transform(
					[sources](const std::size_t count) noexcept -> NormalSummonRequirement
					{
						return {.tributes = static_cast<std::uint8_t>(count), .sources = sources};
					}
				) |
				std::ranges::to<std::vector<NormalSummonRequirement>>();
	}

	auto Duel::can_advance_phase() const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		return {};
	}

	auto Duel::can_normal_summon(const state::reference_slot_type card, const domain::MonsterPlacement placement) const noexcept -> result_type<>
	{
		if (auto check = normal_summon_checks(card, placement);
			!check)
		{
			return check;
		}

		if (const auto requirements = normal_summon_requirements(card);
			!std::ranges::contains(requirements, 0, &NormalSummonRequirement::tributes))
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster requires tributes");
		}

		return {};
	}

	auto Duel::can_tribute_summon(
		const state::reference_slot_type card,
		const domain::MonsterPlacement placement,
		const std::span<const state::reference_slot_type> tributes
	) const noexcept -> result_type<>
	{
		if (auto check = normal_summon_checks(card, placement);
			!check)
		{
			return check;
		}

		if (tributes.empty())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "tribute summon requires tributes");
		}

		// 祭品不能重复
		for (std::size_t i = 0; i < tributes.size(); ++i)
		{
			if (const auto first = tributes.first(i);
				std::ranges::contains(first, tributes[i]))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "duplicate tribute");
			}
		}

		// 每个祭品的来源类别(自己场上/对方场上/手牌/墓地)
		std::vector<domain::SummonMaterialSource> sources{};
		sources.reserve(tributes.size());

		for (const auto tribute: tributes)
		{
			const auto source = tribute_source_of(tribute);

			if (!source.has_value())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "tribute cannot be used as material");
			}

			sources.push_back(*source);
		}

		// 必须存在一种要求能同时容纳这组祭品(数量 + 来源)
		const auto requirements = normal_summon_requirements(card);

		const auto matched = std::ranges::any_of(
			requirements,
			[&](const NormalSummonRequirement& requirement) noexcept -> bool
			{
				if (requirement.tributes != tributes.size())
				{
					return false;
				}

				return std::ranges::all_of(
					sources,
					[&](const domain::SummonMaterialSource source) noexcept -> bool
					{
						return requirement.sources.contains(source);
					}
				);
			}
		);

		if (!matched)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "no summon procedure accepts these tributes");
		}

		return {};
	}

	auto Duel::can_declare_attack(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) const noexcept -> result_type<>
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

		if (!state::is_face_up_attack(attacker))
		{
			return fail(domain::RejectReason::WRONG_POSITION, "attacker must be face-up attack");
		}

		if (has_attacked(attacker) || attacker.get().cannot_attack(turn_.turn_id()))
		{
			return fail(domain::RejectReason::ALREADY_PERFORMED, "monster cannot attack this turn");
		}

		const auto targets = field_monsters(domain::opponent_of(turn_.turn_player()));

		if (!target.has_value())
		{
			if (!targets.empty())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "direct attack requires empty opponent field");
			}

			return {};
		}

		if (const auto is_opponent_target = std::ranges::contains(targets, *target);
			!is_opponent_target)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "target must be an opponent monster");
		}

		return {};
	}

	auto Duel::can_activate(const state::reference_slot_type source, const dsl::EffectRef effect) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		// 现在轮到谁发动:连锁窗口里由优先权决定,否则是回合玩家
		const auto actor = chain_priority_.value_or(turn_.turn_player());

		if (source.get().controller() != actor)
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		const auto zone = state::zone_of(source);

		// 来源:自己场上四区,或手牌里的魔法卡(卡的发动)
		constexpr utility::EnumMask on_field_zones
		{
				domain::Zone::MONSTER,
				domain::Zone::EXTRA_MONSTER,
				domain::Zone::SPELL_TRAP,
				domain::Zone::FIELD_SPELL,
		};

		const auto from_hand = zone == domain::Zone::HAND;

		if (!on_field_zones.contains(zone) && !from_hand)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect source must be on field or in hand");
		}

		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto* activated = std::get_if<dsl::ActivatedEffect>(&definition->body);
		if (activated == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect cannot be activated");
		}

		// 脚本声明的发动区域(空 = 不限制,按卡类型默认)
		if (!activated->activation_zones.empty() && !activated->activation_zones.contains(zone))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "effect cannot be activated in this zone");
		}

		// 手牌发动:只有魔法卡的"卡的发动"
		if (from_hand)
		{
			if (!interpreter_.state_resolver().origin_is_spell_card(source))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "only spells can be activated from hand (set traps first)");
			}

			if (!std::holds_alternative<dsl::CardActivation>(activated->activation))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "hand card requires a card activation");
			}

			if (!spell_activation_placement(source).has_value())
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "no zone for spell activation");
			}
		}

		// 盖放的魔陷:盖放的当回合不能发动(读移动来源,不额外存状态)
		if (!from_hand && (zone == domain::Zone::SPELL_TRAP || zone == domain::Zone::FIELD_SPELL) && state::is_face_down(source))
		{
			const auto& move = source.get().move_provenance();

			if (move.reason.contains(domain::Reason::SET) && move.turn_id == turn_.turn_id())
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "spell/trap set this turn cannot be activated");
			}
		}

		// 非连锁中(主动发动)只允许主阶段;连锁窗口不限阶段
		if (chain_.empty() && !is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "activation requires main phase");
		}

		// 咒文速度:连锁中必须不低于最后一环,且至少 2 速(1速不能连锁)
		if (!chain_.empty())
		{
			const auto speed = std::to_underlying(effect_speed(source, effect));
			const auto last = std::to_underlying(chain_.back().speed());

			if (speed < last || speed < std::to_underlying(domain::EffectSpeed::QUICK))
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "spell speed too low to chain");
			}
		}

		const execution::Context context{turn_.turn_player(), source};
		if (const auto check = interpreter_.can_activate(*activated, context);
			check.rejected())
		{
			return fail(check.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation check failed");
		}

		return {};
	}

	auto Duel::can_set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) const noexcept -> result_type<>
	{
		if (!initialized_)
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}

		if (outcome_.has_value())
		{
			return fail(domain::RejectReason::DUEL_FINISHED, "duel already finished");
		}

		if (!is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "set requires main phase");
		}

		if (card.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		if (state::zone_of(card) != domain::Zone::HAND)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "set requires a card in hand");
		}

		const auto& resolver = interpreter_.state_resolver();

		const auto is_spell = resolver.origin_is_spell_card(card);
		const auto is_trap = resolver.origin_is_trap_card(card);

		if (!is_spell && !is_trap)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "only spells/traps can be set");
		}

		const state::Query query{state_};

		const auto* field_spell = std::get_if<domain::FieldSpellPlacement>(&placement);
		const auto* spell_trap = std::get_if<domain::SpellTrapPlacement>(&placement);

		if (field_spell != nullptr)
		{
			// 场地魔法只能盖在场地魔法区
			if (!resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "only field spells can be set in the field spell zone");
			}

			if (query.count_zone_card(turn_.turn_player(), domain::Zone::FIELD_SPELL) != 0)
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "field spell zone occupied");
			}

			return {};
		}

		if (spell_trap != nullptr)
		{
			if (resolver.card_subtypes(card).contains(domain::CardSubtype::FIELD))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "field spell must be set in the field spell zone");
			}

			if (!query.is_location_empty(turn_.turn_player(), domain::SpellTrapLocation{.column = spell_trap->column}))
			{
				return fail(domain::RejectReason::ZONE_OCCUPIED, "spell/trap zone occupied");
			}

			return {};
		}

		return fail(domain::RejectReason::INVALID_TARGET, "invalid placement for set");
	}

	// ================================================================
	// 动作
	// ================================================================

	auto Duel::advance_phase() noexcept -> result_type<>
	{
		if (auto check = can_advance_phase();
			!check)
		{
			return check;
		}

		if (turn_.advance_phase())
		{
			return {};
		}

		// 已是END:结束回合并开启下一回合
		if (!turn_.end_turn())
		{
			return fail(domain::RejectReason::WRONG_PHASE, "cannot end turn");
		}

		return begin_turn();
	}

	auto Duel::normal_summon(const state::reference_slot_type card, const domain::MonsterPlacement placement) noexcept -> result_type<>
	{
		if (auto check = can_normal_summon(card, placement);
			!check)
		{
			return check;
		}

		// 判定已覆盖所有拒绝条件,以下不再失败
		const auto from = card.get().placement();
		const auto subtypes = interpreter_.state_resolver().card_subtypes(card);

		state::Modify modify{state_};

		modify.place(modify.acquire(card), turn_.turn_player(), placement);
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			turn_.turn_player(),
			domain::SummonMethod::NORMAL,
			from,
			{}
		);

		turn_state_.normal_summoned = true;

		// 召唤成功开时点
		execution::EventWindow window{domain::EventCode::NORMAL_SUMMON_SUCCESS, card};

		return open_timing({&window, 1});
	}

	auto Duel::tribute_summon(const state::reference_slot_type card, const domain::MonsterPlacement placement, const std::span<const state::reference_slot_type> tributes) noexcept -> result_type<>
	{
		if (auto check = can_tribute_summon(card, placement, tributes);
			!check)
		{
			return check;
		}

		const auto from = card.get().placement();
		const auto subtypes = interpreter_.state_resolver().card_subtypes(card);

		state::Modify modify{state_};

		std::vector<execution::EventWindow> windows{};

		// 先解放祭品;解放与召唤成功进同一时点
		for (const auto tribute: tributes)
		{
			modify.move_to_graveyard(modify.acquire(tribute), {domain::Reason::RELEASE});

			windows.emplace_back(domain::EventCode::RELEASED, tribute);
			windows.emplace_back(domain::EventCode::SENT_TO_GRAVEYARD, tribute);
		}

		modify.place(modify.acquire(card), turn_.turn_player(), placement);
		modify.set_summon_record(
			modify.acquire(card),
			subtypes,
			turn_.turn_player(),
			domain::SummonMethod::TRIBUTE,
			from,
			state::reference_slots_type{tributes.begin(), tributes.end()}
		);

		turn_state_.normal_summoned = true;

		windows.emplace_back(domain::EventCode::NORMAL_SUMMON_SUCCESS, card);

		return open_timing(windows);
	}

	auto Duel::declare_attack(const state::reference_slot_type attacker, const std::optional<state::reference_slot_type> target) noexcept -> result_type<>
	{
		if (auto check = can_declare_attack(attacker, target); !check)
		{
			return check;
		}

		{
			state::Modify modify{state_};

			modify.mark_attacked(modify.acquire(attacker));
		}

		// 攻击宣言时点
		const execution::EventWindow declared{domain::EventCode::ATTACK_DECLARED, attacker};
		if (auto opened = open_timing({&declared, 1});
			!opened)
		{
			return opened;
		}

		return resolve_battle(attacker, target);
	}

	auto Duel::activate(const state::reference_slot_type source, const dsl::EffectRef effect) noexcept -> result_type<>
	{
		if (auto check = can_activate(source, effect);
			!check)
		{
			return check;
		}

		// 第一环
		chain_.clear();

		if (auto opened = append_chain_link(source, effect);
			!opened)
		{
			return opened;
		}

		// 连锁窗口 → 结算
		const auto opened = run_chain_window();

		chain_priority_ = std::nullopt;

		if (!opened)
		{
			chain_.clear();

			return opened;
		}

		const auto settled = settle_chain();

		chain_.clear();

		return settled;
	}

	auto Duel::set_spell_trap(const state::reference_slot_type card, const domain::Placement placement) noexcept -> result_type<>
	{
		if (auto check = can_set_spell_trap(card, placement);
			!check)
		{
			return check;
		}

		state::Modify modify{state_};

		// 盖放也是一次移动:MoveProvenance记下回合与移动前位置(手牌)
		std::visit(
			utility::Overloaded
			{
					[&](const domain::SpellTrapPlacement p) noexcept -> void
					{
						modify.move_to_spell_trap(modify.acquire(card), {domain::Reason::SET}, p);
					},
					[&](const domain::FieldSpellPlacement p) noexcept -> void
					{
						modify.move_to_field_spell(modify.acquire(card), {domain::Reason::SET}, p);
					},
					[](const auto&) noexcept -> void {},
			},
			placement
		);

		return {};
	}

	// ================================================================
	// 合法动作目录
	// ================================================================

	auto Duel::catalog() const noexcept -> std::vector<CatalogAction>
	{
		if (!initialized_ || outcome_.has_value())
		{
			return {};
		}

		std::vector<CatalogAction> actions{};

		// 连锁窗口里只能"发动"或放过
		if (chain_priority_.has_value())
		{
			return {CatalogAction::ACTIVATE};
		}

		// 总是可以推进阶段
		actions.push_back(CatalogAction::ADVANCE_PHASE);

		if (is_main_phase(turn_.phase()))
		{
			// 主要阶段可以通常召唤/发动效果/盖放魔陷
			actions.push_back(CatalogAction::NORMAL_SUMMON);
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

	auto Duel::expand(const CatalogAction action) const noexcept -> std::vector<CatalogEntry>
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
			case CatalogAction::DECLARE_ATTACK:
			{
				return expand_declare_attack();
			}
			case CatalogAction::ACTIVATE:
			{
				return expand_activate();
			}
			case CatalogAction::SET_SPELL_TRAP:
			{
				return expand_set_spell_trap();
			}
		}

		return {};
	}

	auto Duel::snapshot() const noexcept -> Snapshot
	{
		// 连锁不进入快照:只允许在"动作处理完"的安全同步点取快照
		LIBASSERT_DEBUG_ASSERT(chain_.empty() && "snapshot requires an idle chain");

		const state::Query query{state_};

		Snapshot snapshot
		{
				.random_sequence = {},
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.normal_summoned = turn_state_.normal_summoned,
				.outcome = outcome_,
				.player_boards = {},
				.cards = {},
				.hidden_data = query.hidden_data(),
		};

		// 随机源:按文本序列化,恢复时同格式读回
		{
			std::ostringstream stream{};
			stream << random_;
			snapshot.random_sequence = stream.str();
		}

		const auto to_handle = [this](const state::reference_slot_type card) noexcept -> Handle
		{
			return handles_.handle_of(card).value_or(Handle{});
		};

		// 双方面板:生命值 + 卡组顺序
		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			auto& board = snapshot.player_boards[std::to_underlying(player)];

			board.life_points = query.life_points(player);

			for (const auto card: query.collect_zone_card(player, domain::Zone::DECK))
			{
				board.deck_zones.push_back(to_handle(card));
			}
		}

		// 所有卡牌实例
		for (const auto card: query.instances())
		{
			const auto& instance = card.get();
			const auto& state = instance.state();
			const auto& record = state.summon_record;

			Snapshot::CardState card_state
			{
					.code = state.code,
					.owner = state.owner,
					.controller = state.controller,
					.placement = state.placement,
					.overlays = instance.overlays() | std::views::transform(to_handle) | std::ranges::to<Snapshot::reference_slots_type>(),
					.face_up_generation = state.face_up_generation,
					.properly_summoned = state.properly_summoned,
					.token = state.token,
					.cannot_attack_turn = state.cannot_attack_turn,
					.attacked_turn = state.attacked_turn,
					.move_provenance =
					{
							.controller = state.move_provenance.controller,
							.reason = state.move_provenance.reason,
							.turn_id = state.move_provenance.turn_id,
							.placement = state.move_provenance.placement,
							.effect = state.move_provenance.effect,
					},
					.summon_record =
					{
							.controller = record.controller,
							.method = record.method,
							.turn_id = record.turn_id,
							.from = record.from,
							.materials = record.materials | std::views::transform(to_handle) | std::ranges::to<Snapshot::reference_slots_type>(),
					},
			};

			snapshot.cards.emplace(to_handle(card), std::move(card_state));
		}

		return snapshot;
	}

	auto Duel::restore(const Snapshot& snapshot) noexcept -> result_type<>
	{
		// 先做快照自检:失败必须发生在改动状态之前
		for (const auto& deck_zones: snapshot.player_boards | std::views::transform(&Snapshot::PlayerBoard::deck_zones))
		{
			for (const auto handle: deck_zones)
			{
				if (!snapshot.cards.contains(handle))
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot deck references unknown handle");
				}
			}
		}

		// 就地重置:State与HandleTable都是同一对象,内容重建

		state_.reset();
		handles_.clear();
		turn_state_ = TurnState{};
		turn_state_.normal_summoned = snapshot.normal_summoned;

		// 连锁不进入快照:恢复后必须是空链
		chain_.clear();
		chain_priority_ = std::nullopt;

		// 1.建实例并恢复handle
		for (const auto& [handle, card_state]: snapshot.cards)
		{
			auto& instance = state_.create_card(card_state.owner, card_state.code);
			handles_.rebind(handle, instance);
		}

		state::Modify modify{state_};

		// 2.把卡放回各自位置(容器成员关系)
		for (const auto& [handle, card_state]: snapshot.cards)
		{
			const auto resolved = handles_.resolve(handle);
			if (!resolved.has_value())
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "snapshot handle unresolved");
			}

			modify.place(modify.acquire(*resolved), card_state.controller, card_state.placement);
		}

		// 3.卡组顺序
		for (const auto& deck_zones: snapshot.player_boards | std::views::transform(&Snapshot::PlayerBoard::deck_zones))
		{
			for (const auto handle: deck_zones)
			{
				const auto resolved = handles_.resolve(handle);
				if (!resolved.has_value())
				{
					return fail(domain::RejectReason::CANNOT_ACTIVATE, "snapshot deck handle unresolved");
				}

				modify.move_to_deck_top(modify.acquire(*resolved), {domain::Reason::RULE});
			}
		}

		// 4.生命值与回合(召唤记录的回合ID依赖它)
		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			modify.set_life_points(player, snapshot.player_boards[std::to_underlying(player)].life_points);
		}

		turn_ = {snapshot.turn_player, snapshot.turn_id, snapshot.phase};
		modify.set_turn_id(snapshot.turn_id);

		// 5.整体写回每张卡的运行时状态(槽位从句柄换回引用)
		for (const auto& [handle, card_state]: snapshot.cards)
		{
			const auto resolved = handles_.resolve(handle);
			if (!resolved.has_value())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "snapshot handle unresolved");
			}

			state::CardState new_state
			{
					.code = card_state.code,
					.owner = card_state.owner,
					.controller = card_state.controller,
					.placement = card_state.placement,
					.overlays = {},
					.face_up_generation = card_state.face_up_generation,
					.properly_summoned = card_state.properly_summoned,
					.token = card_state.token,
					.cannot_attack_turn = card_state.cannot_attack_turn,
					.attacked_turn = card_state.attacked_turn,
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
							.materials = {},
					},
			};

			for (const auto overlay: card_state.overlays)
			{
				const auto reference = handles_.resolve(overlay);
				if (!reference.has_value())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot overlay unresolved");
				}

				new_state.overlays.push_back(*reference);
			}

			for (const auto material: card_state.summon_record.materials)
			{
				const auto reference = handles_.resolve(material);
				if (!reference.has_value())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot summon material unresolved");
				}

				new_state.summon_record.materials.push_back(*reference);
			}

			modify.restore(modify.acquire(*resolved), std::move(new_state));
		}

		modify.set_hidden_data(snapshot.hidden_data);

		// 随机源:与 snapshot() 相同的文本格式
		{
			std::istringstream stream{snapshot.random_sequence};
			stream >> random_;
		}

		outcome_ = snapshot.outcome;

		initialized_ = true;

		return {};
	}
}
