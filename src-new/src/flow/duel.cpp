#include <cg/flow/duel.hpp>

#include <algorithm>
#include <array>
#include <ranges>
#include <set>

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
			std::ranges::fill_n(mask.begin(), k, true);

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
		if (turn_state_.drew_in_draw_phase)
		{
			return {};
		}

		turn_state_.drew_in_draw_phase = true;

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

	auto Duel::required_tributes(const state::reference_slot_type card) const noexcept -> std::size_t
	{
		// 规则:5-6星1只,7星以上2只
		const auto level = interpreter_.state_resolver().level(card);

		if (level >= 7)
		{
			return 2;
		}

		if (level >= 5)
		{
			return 1;
		}

		return 0;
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

		constexpr auto tracked_zones = std::array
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
		constexpr auto field_zones = utility::EnumMask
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

	// ================================================================
	// 判定
	// ================================================================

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

		if (required_tributes(card) > 0)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster requires tributes");
		}

		return {};
	}

	auto Duel::can_tribute_summon(const state::reference_slot_type card,
	                              const domain::MonsterPlacement placement,
	                              const std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>
	{
		if (auto check = normal_summon_checks(card, placement);
			!check)
		{
			return check;
		}

		const auto required = required_tributes(card);

		if (required == 0)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "monster does not require tributes");
		}

		if (tributes.size() != required)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "wrong tribute count");
		}

		constexpr utility::EnumMask monster_zones{domain::Zone::MONSTER, domain::Zone::EXTRA_MONSTER};

		for (std::size_t i = 0; i < tributes.size(); ++i)
		{
			const auto tribute = tributes[i];

			if (tribute.get().controller() != turn_.turn_player())
			{
				return fail(domain::RejectReason::INVALID_TARGET, "tribute must be your monster");
			}

			if (!monster_zones.contains(state::zone_of(tribute)))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "tribute must be on your field");
			}

			if (const auto first = tributes.first(i);
				std::ranges::contains(first, tribute))
			{
				return fail(domain::RejectReason::INVALID_TARGET, "duplicate tribute");
			}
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

		if (source.get().controller() != turn_.turn_player())
		{
			return fail(domain::RejectReason::NOT_YOUR_TURN, "not your card");
		}

		const auto zone = state::zone_of(source);
		if (zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER &&
		    zone != domain::Zone::SPELL_TRAP && zone != domain::Zone::FIELD_SPELL)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect source must be on field");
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

		// 最小切片只允许主阶段发动(完整时点/速度判定还没实现)
		if (!is_main_phase(turn_.phase()))
		{
			return fail(domain::RejectReason::WRONG_PHASE, "activation requires main phase");
		}

		const execution::Context context{turn_.turn_player(), source};
		if (const auto check = interpreter_.can_activate(*activated, context);
			check.rejected())
		{
			return fail(check.reason.value_or(domain::RejectReason::CANNOT_ACTIVATE), "activation check failed");
		}

		return {};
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

		const auto* definition = interpreter_.card_set().find_effect(effect);
		if (definition == nullptr)
		{
			return fail(domain::RejectReason::INVALID_TARGET, "effect not found");
		}

		const auto& activated = std::get<dsl::ActivatedEffect>(definition->body);

		// 激活并结算(condition → cost → target → 效果处理)
		execution::Context context{turn_.turn_player(), source};
		if (!interpreter_.execute(activated, context))
		{
			return fail(domain::RejectReason::CANNOT_ACTIVATE, "activation failed");
		}

		if (settle_life_points())
		{
			return {};
		}

		// 结算产生的事件并入同一时点
		const auto windows =
				context.pending_events |
				// std::views::transform(
				// 	[](const execution::PendingEvent& event) noexcept -> execution::EventWindow
				// 	{
				// 		return execution::EventWindow{event.code, event.card};
				// 	}
				// ) |
				std::ranges::to<std::vector<execution::EventWindow>>();

		return open_timing(windows);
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

		// 总是可以推进阶段
		actions.push_back(CatalogAction::ADVANCE_PHASE);

		if (is_main_phase(turn_.phase()))
		{
			// 主要阶段可以通常召唤/发动效果
			actions.push_back(CatalogAction::NORMAL_SUMMON);
			actions.push_back(CatalogAction::ACTIVATE);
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

		const auto make_entry = [action]() noexcept -> CatalogEntry
		{
			return CatalogEntry
			{
					.action = action,
					.available = false,
					.reason = std::nullopt,
					.card = std::nullopt,
					.target = std::nullopt,
					.placement = std::nullopt,
					.tributes = {},
					.effect = std::nullopt,
			};
		};

		const auto record = [](CatalogEntry& entry, const result_type<>& check) noexcept -> void
		{
			entry.available = check.has_value();

			if (!check.has_value())
			{
				entry.reason = check.error().reason;
			}
		};

		const auto handle_of = [this](const state::reference_slot_type card) noexcept -> std::optional<Handle>
		{
			const auto handle = handles_.handle_of(card);
			LIBASSERT_DEBUG_ASSERT(handle.has_value());

			return handle;
		};

		const state::Query query{state_};

		std::vector<CatalogEntry> entries{};
		switch (action)
		{
			case CatalogAction::ADVANCE_PHASE:
			{
				auto entry = make_entry();
				record(entry, can_advance_phase());

				entries.push_back(entry);
				break;
			}
			case CatalogAction::NORMAL_SUMMON:
			{
				constexpr auto columns = std::array
				{
						domain::FieldColumn::C1,
						domain::FieldColumn::C2,
						domain::FieldColumn::C3,
						domain::FieldColumn::C4,
						domain::FieldColumn::C5,
				};

				// 召唤 = 表侧攻击;盖放 = 里侧守备
				constexpr auto positions = std::array
				{
						domain::Position::FACE_UP_ATTACK,
						domain::Position::FACE_DOWN_DEFENSE,
				};

				const auto& resolver = interpreter_.state_resolver();
				const auto own_monsters = field_monsters(turn_.turn_player());

				for (const auto card: query.collect_zone_card(turn_.turn_player(), domain::Zone::HAND))
				{
					// 非怪兽手牌没有落点可枚举
					if (!resolver.origin_is_monster_card(card))
					{
						continue;
					}

					const auto handle = handle_of(card);
					if (!handle.has_value())
					{
						continue;
					}

					// 不需要祭品 = 一条空组合;需要祭品 = 场上怪兽的全部组合
					const auto required = required_tributes(card);

					const auto material_sets = required == 0
						                           ? std::vector<state::reference_slots_type>{state::reference_slots_type{}}
						                           : combinations(own_monsters, required);

					for (const auto& materials: material_sets)
					{
						auto tributes = std::vector<Handle>{};
						tributes.reserve(materials.size());

						for (const auto material: materials)
						{
							const auto material_handle = handle_of(material);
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

						for (const auto column: columns)
						{
							for (const auto position: positions)
							{
								const auto placement = domain::MonsterPlacement{.column = column, .position = position};

								auto entry = make_entry();
								entry.card = handle;
								entry.placement = placement;
								entry.tributes = tributes;

								record(
									entry,
									required == 0
										? can_normal_summon(card, placement)
										: can_tribute_summon(card, placement, materials)
								);

								entries.push_back(std::move(entry));
							}
						}
					}
				}

				break;
			}
			case CatalogAction::DECLARE_ATTACK:
			{
				const auto targets = field_monsters(domain::opponent_of(turn_.turn_player()));

				for (const auto attacker: field_monsters(turn_.turn_player()))
				{
					// 表侧攻击以外不能宣言攻击
					if (!state::is_face_up_attack(attacker))
					{
						continue;
					}

					const auto handle = handle_of(attacker);
					if (!handle.has_value())
					{
						continue;
					}

					// 直接攻击(对方场上无怪兽才可行,由判定给理由)
					{
						auto entry = make_entry();
						entry.card = handle;

						record(entry, can_declare_attack(attacker, std::nullopt));

						entries.push_back(entry);
					}

					for (const auto target: targets)
					{
						const auto target_handle = handle_of(target);
						if (!target_handle.has_value())
						{
							continue;
						}

						auto entry = make_entry();
						entry.card = handle;
						entry.target = target_handle;

						record(entry, can_declare_attack(attacker, target));

						entries.push_back(entry);
					}
				}

				break;
			}
			case CatalogAction::ACTIVATE:
			{
				constexpr auto zones = utility::EnumMask
				{
						domain::Zone::MONSTER,
						domain::Zone::EXTRA_MONSTER,
						domain::Zone::SPELL_TRAP,
						domain::Zone::FIELD_SPELL,
				};

				for (const auto card: query.collect_zones_card(turn_.turn_player(), zones))
				{
					const auto code = card.get().code();
					if (!code.has_value())
					{
						continue;
					}

					const auto* script = interpreter_.card_set().find_script(*code);
					if (script == nullptr)
					{
						continue;
					}

					const auto handle = handle_of(card);
					if (!handle.has_value())
					{
						continue;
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

						auto entry = make_entry();
						entry.card = handle;
						entry.effect = ref;

						record(entry, can_activate(card, ref));

						entries.push_back(entry);
					}
				}

				break;
			}
			default: // NOLINT(clang-diagnostic-covered-switch-default)
			{
				std::unreachable();
			}
		}

		return entries;
	}

	// ================================================================
	// 快照
	// ================================================================

	auto Duel::snapshot() const noexcept -> Snapshot
	{
		const state::Query query{state_};

		Snapshot snapshot
		{
				.turn_id = turn_.turn_id(),
				.turn_player = turn_.turn_player(),
				.phase = turn_.phase(),
				.life_points = {},
				.drew_in_draw_phase = turn_state_.drew_in_draw_phase,
				.normal_summoned = turn_state_.normal_summoned,
				.cards = {},
				.zones = {},
		};

		snapshot.life_points[0] = query.life_points(domain::Player::FIRST);
		snapshot.life_points[1] = query.life_points(domain::Player::SECOND);

		for (const auto card: query.instances())
		{
			const auto& instance = card.get();

			Snapshot::Card entry
			{
					.handle = handles_.handle_of(card).value_or(Handle{}),
					.owner = instance.owner(),
					.code = instance.code(),
					.placement = instance.placement(),
					.controller = instance.controller(),
					.summon_info = std::nullopt,
					.attacked_info = std::nullopt,
			};

			if (instance.properly_summoned())
			{
				const auto& record = instance.summon_record();

				LIBASSERT_DEBUG_ASSERT(
					std::ranges::all_of(
						record.materials,
						[this](const state::reference_slot_type material) noexcept -> bool
						{
						return handles_.handle_of(material).has_value();
						}
					)
				);
				auto materials =
						record.materials |
						std::views::transform(
							[this](const state::reference_slot_type material) noexcept -> Handle
							{
								return handles_.handle_of(material).value_or({});
							}
						) |
						std::ranges::to<std::vector<Handle>>();

				entry.summon_info = Snapshot::Card::SummonInfo
				{
						.turn = record.turn_id,
						.method = record.method,
						.from = record.from,
						.materials = std::move(materials),
				};
			}

			if (instance.has_attacked(turn_.turn_id()))
			{
				entry.attacked_info = {.turn = turn_.turn_id()};
			}

			snapshot.cards.push_back(entry);
		}

		// 卡组顺序(抽卡依赖它)
		for (const auto player: {domain::Player::FIRST, domain::Player::SECOND})
		{
			Snapshot::Zone zone{.player = player, .zone = domain::Zone::DECK, .cards = {}};

			for (const auto card: query.collect_zone_card(player, domain::Zone::DECK))
			{
				// FIXME: 未登记的卡牌实例?
				zone.cards.push_back(handles_.handle_of(card).value_or(Handle{}));
			}

			snapshot.zones.push_back(std::move(zone));
		}

		return snapshot;
	}

	auto Duel::restore(const Snapshot& snapshot) noexcept -> result_type<>
	{
		// 先做快照自检:失败必须发生在改动状态之前
		{
			std::set<Handle> known{};

			for (const auto& entry: snapshot.cards)
			{
				if (!known.insert(entry.handle).second)
				{
					return fail(domain::RejectReason::INVALID_TARGET, "snapshot contains duplicate handle");
				}
			}

			for (const auto& zone: snapshot.zones)
			{
				for (const auto card: zone.cards)
				{
					if (!known.contains(card))
					{
						return fail(domain::RejectReason::INVALID_TARGET, "snapshot zone references unknown handle");
					}
				}
			}
		}

		// 就地重置: State与HandleTable都是同一对象,内容重建

		state_.reset();
		handles_.clear();
		turn_state_ = TurnState{};
		outcome_ = std::nullopt;

		// 1.建实例并恢复handle
		for (const auto& entry: snapshot.cards)
		{
			auto& instance = state_.create_card(entry.owner, entry.code);
			handles_.rebind(entry.handle, instance);
		}

		state::Modify modify{state_};

		// 2.放回各卡的位置
		for (const auto& entry: snapshot.cards)
		{
			const auto resolved = handles_.resolve(entry.handle);
			if (!resolved.has_value())
			{
				return fail(domain::RejectReason::CANNOT_ACTIVATE, "snapshot handle unresolved");
			}

			modify.place(modify.acquire(*resolved), entry.controller, entry.placement);
		}

		// 3.卡组顺序(从底部开始放,保证顶部一致)
		for (const auto& zone: snapshot.zones)
		{
			for (const auto card: zone.cards | std::views::reverse)
			{
				const auto resolved = handles_.resolve(card);
				if (!resolved.has_value())
				{
					return fail(domain::RejectReason::CANNOT_ACTIVATE, "snapshot zone handle unresolved");
				}

				modify.move_to_deck_top(modify.acquire(*resolved), {domain::Reason::RULE});
			}
		}

		// 4.生命值与回合(召唤记录的回合ID依赖它)
		modify.set_life_points(domain::Player::FIRST, snapshot.life_points[0]);
		modify.set_life_points(domain::Player::SECOND, snapshot.life_points[1]);

		// 重建Turn
		turn_ = {snapshot.turn_player, snapshot.turn_id, snapshot.phase};
		modify.set_turn_id(snapshot.turn_id);

		// 5.召唤记录与攻击标记
		for (const auto& entry: snapshot.cards)
		{
			const auto resolved = handles_.resolve(entry.handle);
			if (!resolved.has_value())
			{
				continue;
			}

			auto& instance = modify.acquire(*resolved);

			if (entry.summon_info.has_value())
			{
				LIBASSERT_DEBUG_ASSERT(
					std::ranges::all_of(
						entry.summon_info->materials,
						[this](const Handle material) noexcept -> bool
						{
						return handles_.resolve(material).has_value();
						}
					)
				);

				auto materials =
						entry.summon_info->materials |
						std::views::transform(
							[this](const Handle material) noexcept -> state::reference_slot_type
							{
								return *handles_.resolve(material);
							}
						) |
						std::ranges::to<state::reference_slots_type>();

				modify.set_summon_record(
					instance,
					interpreter_.state_resolver().card_subtypes(instance),
					entry.controller,
					entry.summon_info->method,
					entry.summon_info->turn,
					entry.summon_info->from,
					std::move(materials)
				);
			}

			if (entry.attacked_info.has_value())
			{
				modify.mark_attacked(instance, entry.attacked_info->turn);
			}
		}

		turn_state_.drew_in_draw_phase = snapshot.drew_in_draw_phase;
		turn_state_.normal_summoned = snapshot.normal_summoned;

		initialized_ = true;

		return {};
	}
}
