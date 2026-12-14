#include <cg/state/modify.hpp>

#include <algorithm>
#include <limits>

#include <cg/state/query.hpp>

#include <libassert/assert.hpp>

namespace cg::state
{
	auto Modify::get_data() noexcept -> State::ModifyData
	{
		// 静默诸如`将成员函数设为const`的提示/警告
		std::ignore = this;

		return State::ModifyData{state_};
	}

	auto Modify::get_card_state(CardInstance& card) noexcept -> CardState&
	{
		// 静默诸如`将成员函数设为const`的提示/警告
		std::ignore = this;

		return card.state();
	}

	Modify::Modify(State& state) noexcept
		: state_{state} {}

	auto Modify::test_set_hidden_data(const HiddenData& new_hidden_data) noexcept -> void
	{
		const auto data = get_data();
		auto& hidden_data = data.hidden_data.get();

		hidden_data = new_hidden_data;
	}

	auto Modify::acquire(const reference_slot_type card) noexcept -> CardInstance&
	{
		const auto data = get_data();
		auto& instances = data.instances.get();

		// return const_cast<CardInstance&>(card.get());
		auto it = std::ranges::find(instances, card.get());
		LIBASSERT_DEBUG_ASSERT(it != instances.end());
		return *it;
	}

	auto Modify::set_turn_id(const domain::TurnId new_turn_id) noexcept -> void
	{
		const auto data = get_data();
		auto& turn_id = data.turn_id.get();

		turn_id = new_turn_id;
	}

	auto Modify::restore(
		const domain::TurnId new_turn_id,
		const HiddenData& new_hidden_data,
		std::array<ScriptStatePerPlayerList, 2> new_player_states,
		LingeringModifierList new_lingering_modifiers
	) noexcept -> void
	{
		const auto data = get_data();
		auto& turn_id = data.turn_id.get();
		auto& hidden_data = data.hidden_data.get();
		auto& player_states = data.player_states.get();
		auto& lingering_modifiers = data.lingering_modifiers.get();

		turn_id = new_turn_id;
		hidden_data = new_hidden_data;
		player_states = std::move(new_player_states);
		lingering_modifiers = std::move(new_lingering_modifiers);
	}

	auto Modify::set_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> value) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.set_life_points(player, value);
	}

	auto Modify::change_life_points(const domain::Player player, const std::underlying_type_t<domain::AttackDefense> delta) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.change_life_points(player, delta);
	}

	auto Modify::shuffle_deck(const domain::Player player, std::mt19937_64& random) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		field.shuffle_deck(player, random);
	}

	auto Modify::draw_cards(const PeekDeckResult& peek_result) noexcept -> reference_slots_type
	{
		LIBASSERT_DEBUG_ASSERT(!peek_result.insufficient());

		return draw_available_cards(peek_result);
	}

	auto Modify::draw_available_cards(const PeekDeckResult& peek_result) noexcept -> reference_slots_type
	{
		reference_slots_type result{};
		result.reserve(peek_result.cards.size());

		for (const auto& peek: peek_result.cards)
		{
			move_to_hand(acquire(peek), {domain::Reason::DRAW});
			result.emplace_back(peek);
		}

		return result;
	}

	auto Modify::set_player_state(const domain::Player player, const ScriptStatePerPlayer& state) noexcept -> void
	{
		const auto data = get_data();
		auto& player_states = data.player_states.get();
		auto& player_state = player_states[std::to_underlying(player)];

		// 已存在: 覆盖
		if (const auto it = std::ranges::find(player_state, state.key, &ScriptStatePerPlayer::key);
			it != player_state.end())
		{
			it->lifetime = state.lifetime;
			it->value = state.value;
		}

		// 保持按key升序:指纹与快照不依赖写入顺序
		const auto it = std::ranges::upper_bound(player_state, state.key, {}, &ScriptStatePerPlayer::key);
		player_state.insert(it, state);
	}

	auto Modify::set_player_state(const domain::Player player, const dsl::StateKey key, const dsl::StateLifetime lifetime, const ScriptStatePerPlayer::value_type value) noexcept -> void
	{
		set_player_state(player, {.key = key, .lifetime = lifetime, .value = value});
	}

	auto Modify::clear_player_state(const domain::Player player, const dsl::StateKey key) noexcept -> void
	{
		const auto data = get_data();
		auto& player_states = data.player_states.get();
		auto& player_state = player_states[std::to_underlying(player)];

		std::erase_if(
			player_state,
			[key](const ScriptStatePerPlayer& state) noexcept -> bool
			{
				return state.key == key;
			}
		);
	}

	auto Modify::clear_states(const dsl::StateLifetime lifetime) noexcept -> void
	{
		const auto data = get_data();
		auto& player_states = data.player_states.get();

		for (auto& instance: data.instances.get())
		{
			auto& card_state = instance.state();

			std::erase_if(
				card_state.script_states,
				[lifetime](const ScriptStatePerCard& entry) noexcept -> bool
				{
					return entry.lifetime == lifetime;
				}
			);
		}

		for (auto& player_state: player_states)
		{
			std::erase_if(
				player_state,
				[lifetime](const ScriptStatePerPlayer& entry) noexcept -> bool
				{
					return entry.lifetime == lifetime;
				}
			);
		}
	}

	auto Modify::add_lingering_modifier(LingeringModifier modifier) noexcept -> void
	{
		const auto data = get_data();
		auto& lingering_modifiers = data.lingering_modifiers.get();

		lingering_modifiers.push_back(std::move(modifier));
	}

	auto Modify::clear_lingerings(const dsl::StateLifetime lifetime) noexcept -> void
	{
		const auto data = get_data();
		auto& lingering_modifiers = data.lingering_modifiers.get();

		std::erase_if(
			lingering_modifiers,
			[lifetime](const LingeringModifier& entry) noexcept -> bool
			{
				return entry.lifetime == lifetime;
			}
		);
	}

	auto Modify::apply_placement(CardInstance& card, const domain::Placement placement) noexcept -> void
	{
		const auto data = get_data();
		auto& lingering_modifiers = data.lingering_modifiers.get();
		auto& card_state = get_card_state(card);

		const auto old_placement = card_state.placement;
		const auto& new_placement = placement;

		// 其实还可以检查新的表示形式是否是里侧,如果是将身份设置为nullptr
		// 不过统一调用风格(设置为表侧表示时还是要设置一次身份),这里也不如此做(而是也通过设置身份控制)

		// 表侧存在周期结束:离场或从表侧翻到里侧
		// 单纯的攻守表示变化、区域移动或控制权转移不结束周期
		if (
			domain::is_field_zone(old_placement) &&
			(!domain::is_field_zone(new_placement) || (domain::is_face_up(old_placement) && !domain::is_face_up(new_placement)))
		)
		{
			card_state.face_up_generation += 1;
		}

		// 翻面、转移控制权和怪兽区之间移动不切断效果关联
		if (
			domain::zone_of(old_placement) != domain::zone_of(new_placement) &&
			!(domain::is_monster_zone(old_placement) && domain::is_monster_zone(new_placement)) &&
			!(domain::is_backrow_zone(old_placement) && domain::is_backrow_zone(new_placement))
		)
		{
			card_state.relation_generation += 1;
		}

		if (!domain::is_field_zone(old_placement) && domain::is_field_zone(new_placement))
		{
			// 这一回合进场:本回合不能变更表示形式(召唤/盖放/特招都算)
			card_state.turn_flags.add_with(TurnFlag::SUMMONED);
		}

		// 里侧 → 表侧:翻面事实(不分来源;是否算反转召唤由动作本身决定)
		if (domain::is_field_zone(old_placement) && domain::is_field_zone(new_placement)
		    && domain::is_face_down(old_placement) && domain::is_face_up(new_placement))
		{
			card_state.turn_flags.add_with(TurnFlag::FLIPPED);
		}

		// 在场内改变表示形式(不分玩家操作还是效果)
		if (domain::is_field_zone(old_placement) && domain::is_field_zone(new_placement))
		{
			const auto old_position = domain::position_of(old_placement);
			const auto new_position = domain::position_of(new_placement);

			if (old_position.has_value() && new_position.has_value() && *old_position != *new_position)
			{
				card_state.turn_flags.add_with(TurnFlag::POSITION_CHANGED);
			}
		}

		// 离场或翻成里侧:除 PERMANENT/MANUAL 外的脚本状态与持续修饰一起失效
		if (domain::is_field_zone(old_placement))
		{
			const auto clear = [&] noexcept -> void
			{
				// 只有 PERMANENT/MANUAL 例外
				std::erase_if(
					card_state.script_states,
					[](const ScriptStatePerCard& entry) noexcept -> bool
					{
						return entry.lifetime != dsl::StateLifetime::PERMANENT && entry.lifetime != dsl::StateLifetime::MANUAL;
					}
				);

				// 挂在它身上的持续修饰同样失效
				std::erase_if(
					lingering_modifiers,
					[&card](const LingeringModifier& entry) noexcept -> bool
					{
						return
								entry.target == card &&
								entry.lifetime != dsl::StateLifetime::PERMANENT &&
								entry.lifetime != dsl::StateLifetime::MANUAL;
					}
				);
			};

			if (!domain::is_field_zone(new_placement))
			{
				// 离场
				clear();
			}
			else
			{
				// 未离场

				// 表侧->里侧
				if (domain::is_face_up(old_placement) && domain::is_face_down(new_placement))
				{
					clear();
				}
			}
		}

		card_state.placement = new_placement;

		if (const auto zone = domain::zone_of(new_placement); zone == domain::Zone::DECK || zone == domain::Zone::EXTRA_DECK || zone == domain::Zone::HAND)
		{
			// 返回卡组/额外卡组/手牌后不再视为正规召唤过
			card_state.permanent_flags.remove_with(PermanentFlag::PROPERLY_SUMMONED);
		}

		if (const auto zone = domain::zone_of(new_placement);
			zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER && zone != domain::Zone::SPELL_TRAP && zone != domain::Zone::FIELD_SPELL)
		{
			// 移动到非场上区域重置状态
			card_state.turn_flags = {};
			// 召唤无效是场上事实,离场即清空
			card_state.permanent_flags.remove_with(PermanentFlag::SUMMON_NEGATED);
		}
	}

	auto Modify::place(CardInstance& card, const domain::Player controller, const domain::Placement placement) noexcept -> optional_slot_type
	{
		const auto data = get_data();
		auto& field = data.field.get();

		auto& card_state = get_card_state(card);
		const auto owner = card.owner();
		const auto target_player = domain::is_bag_zone(placement) ? owner : controller;

		field.remove(card);

		card_state.controller = controller;
		apply_placement(card, placement);

		return field.place(target_player, card, placement);
	}

	auto Modify::place(CardInstance& card, const domain::Player controller, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		const auto data = get_data();
		auto& field = data.field.get();

		auto& card_state = get_card_state(card);
		const auto owner = card.owner();

		field.remove(card);

		card_state.controller = controller;
		apply_placement(card, domain::placement_of(placement));

		field.place(owner, card, placement, rdp);
	}

	auto Modify::place(CardInstance& card, const domain::Placement placement) noexcept -> optional_slot_type
	{
		return place(card, card.controller(), placement);
	}

	auto Modify::place(CardInstance& card, const domain::AnyBagPlacement placement, const domain::ReturnDeckPlacement rdp) noexcept -> void
	{
		place(card, card.controller(), placement, rdp);
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::Placement placement
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		auto& card_state = get_card_state(card);

		card_state.move_provenance =
		{
				.controller = card.controller(),
				.reason = reason,
				.turn_id = turn_id,
				.placement = card.placement(),
				.effect = std::nullopt
		};

		this->place(card, controller, placement);
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::AnyBagPlacement placement,
		const domain::ReturnDeckPlacement rdp
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		auto& card_state = get_card_state(card);

		card_state.move_provenance =
		{
				.controller = card.controller(),
				.reason = reason,
				.turn_id = turn_id,
				.placement = card.placement(),
				.effect = std::nullopt
		};

		this->place(card, controller, placement, rdp);
	}

	auto Modify::move_to_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::move_to_deck_top(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::TOP);
	}

	auto Modify::move_to_extra_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::EXTRA_DECK);
		const domain::ExtraDeckPlacement placement{.index = static_cast<domain::ExtraDeckPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_hand(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::HAND);
		const domain::HandPlacement placement{.index = static_cast<domain::HandPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_graveyard(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::GRAVEYARD);
		const domain::GraveyardPlacement placement{.index = static_cast<domain::GraveyardPlacement::size_type>(index)};

		move_to(card, card.owner(), reason, placement, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::move_to_banished(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> void
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::BANISHED);
		const domain::BanishedPlacement placement{.index = static_cast<domain::BanishedPlacement::size_type>(index), .position = position};

		move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::MonsterPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_monster(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::MonsterPlacement placement
	) noexcept -> void
	{
		move_to(card, controller, reason, placement);
	}

	auto Modify::move_to_extra_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::ExtraMonsterPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_spell_trap(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::SpellTrapPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_field_spell(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::FieldSpellPlacement placement) noexcept -> void
	{
		move_to(card, card.controller(), reason, placement);
	}

	auto Modify::restore(CardInstance& card, CardState new_state) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		card_state = std::move(new_state);
	}

	auto Modify::clear_turn_flags() noexcept -> void
	{
		const auto data = get_data();
		auto& lingering_modifiers = data.lingering_modifiers.get();

		for (auto& instance: data.instances.get())
		{
			auto& card_state = instance.state();
			card_state.turn_flags = {};

			// 本回合维度的使用的效果次数随回合结束失效;ONCE_*保留
			std::erase_if(
				card_state.effect_uses,
				[](const EffectUse& use) noexcept -> bool
				{
					return dsl::is_turn_scoped(use.kind);
				}
			);

			// 本回合寿命的脚本状态一并清除
			std::erase_if(
				card_state.script_states,
				[](const ScriptStatePerCard& entry) noexcept -> bool
				{
					return entry.lifetime == dsl::StateLifetime::UNTIL_END_OF_TURN;
				}
			);
		}

		// 玩家级状态:本回合寿命的
		for (auto& states: data.player_states.get())
		{
			std::erase_if(
				states,
				[](const ScriptStatePerPlayer& entry) noexcept -> bool
				{
					return entry.lifetime == dsl::StateLifetime::UNTIL_END_OF_TURN;
				}
			);
		}

		// 持续修饰:本回合寿命的
		std::erase_if(
			lingering_modifiers,
			[](const LingeringModifier& entry) noexcept -> bool
			{
				return entry.lifetime == dsl::StateLifetime::UNTIL_END_OF_TURN;
			}
		);
	}

	auto Modify::face_up(CardInstance& card, const domain::CardCode code) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		const auto& placement = card_state.placement;
		if (!domain::is_field_zone(placement) || !domain::is_face_down(placement))
		{
			return;
		}

		// 翻面即公开身份;已知卡密不能被改成另一个(允许幂等设置)
		LIBASSERT_DEBUG_ASSERT(!card_state.code.has_value() || *card_state.code == code, "不允许更改卡牌卡密");
		card_state.code = code;

		card_state.placement = std::visit(
			[]<typename P>(const P& p) noexcept -> domain::Placement
			{
				auto copy = p;

				if constexpr (requires { copy.position; })
				{
					copy.position = domain::Position::FACE_UP_ATTACK;
				}

				return copy;
			},
			placement
		);
	}

	auto Modify::change_position(CardInstance& card, const domain::Position position) noexcept -> bool
	{
		const auto flipped = is_face_down(card);
		const auto column = column_of(card);

		// 不在场上?
		LIBASSERT_DEBUG_ASSERT(column.has_value());

		this->place(
			card,
			card.controller(),
			domain::MonsterPlacement{.column = *column, .position = position}
		);

		return flipped && is_face_up(card);
	}

	auto Modify::negate_summon(CardInstance& card) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		card_state.permanent_flags.add_with(PermanentFlag::SUMMON_NEGATED);
		// 召唤没成立,原先记下的"正规召唤"也不成立
		card_state.permanent_flags.remove_with(PermanentFlag::PROPERLY_SUMMONED);
	}

	auto Modify::flip_summon(CardInstance& card) noexcept -> bool
	{
		const auto column = column_of(card);

		// 不在场上?
		LIBASSERT_DEBUG_ASSERT(column.has_value());

		this->place(
			card,
			card.controller(),
			domain::MonsterPlacement{.column = *column, .position = domain::Position::FACE_UP_ATTACK}
		);

		auto& card_state = get_card_state(card);
		card_state.turn_flags.add_with(TurnFlag::FLIP_SUMMONED);

		return true;
	}

	auto Modify::prevent_attack(CardInstance& card) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		card_state.turn_flags.add_with(TurnFlag::CANNOT_ATTACK);
	}

	auto Modify::mark_attacked(CardInstance& card) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		card_state.turn_flags.add_with(TurnFlag::ATTACKED);
	}

	auto Modify::add_overlay(CardInstance& card, const CardInstance& material) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		card_state.overlays.emplace_back(std::ref(material));
	}

	auto Modify::remove_overlay(CardInstance& card, const CardInstance& material) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		std::erase(card_state.overlays, std::ref(material));
	}

	auto Modify::set_summon_record(
		CardInstance& card,
		const utility::EnumMask<domain::CardSubtype> subtypes,
		const domain::Player controller,
		const domain::SummonMethod method,
		const domain::Placement from,
		reference_slots_type materials
	) noexcept -> void
	{
		const auto data = get_data();
		const auto turn_id = data.turn_id.get();

		auto& card_state = get_card_state(card);

		card_state.summon_record =
		{
				.controller = controller,
				.method = method,
				.turn_id = turn_id,
				.from = from,
				.materials = std::move(materials),
		};

		if (card_state.permanent_flags.contains(PermanentFlag::PROPERLY_SUMMONED))
		{
			return;
		}

		const auto properly_summoned = [&] noexcept -> bool
		{
			switch (card_state.summon_record.method)
			{
				case domain::SummonMethod::NORMAL:
				case domain::SummonMethod::TRIBUTE:
				case domain::SummonMethod::FLIP:
				{
					// 可以通常召唤的怪兽都视为正规召唤
					return true;
				}
				case domain::SummonMethod::RITUAL:
				{
					return subtypes.contains(domain::CardSubtype::RITUAL);
				}
				case domain::SummonMethod::FUSION:
				{
					return subtypes.contains(domain::CardSubtype::FUSION);
				}
				case domain::SummonMethod::SYNCHRO:
				{
					return subtypes.contains(domain::CardSubtype::SYNCHRO);
				}
				case domain::SummonMethod::XYZ:
				{
					return subtypes.contains(domain::CardSubtype::XYZ);
				}
				case domain::SummonMethod::PENDULUM:
				{
					// 可以灵摆召唤的怪兽都视为正规召唤
					return true;
				}
				case domain::SummonMethod::LINK:
				{
					return subtypes.contains(domain::CardSubtype::LINK);
				}
				case domain::SummonMethod::EFFECT_SPECIAL:
				{
					// 如果是特殊召唤,则不能是融合/仪式/同调/超量/连接子类型,否则视为非正规召唤
					constexpr utility::EnumMask excludes
					{
							domain::CardSubtype::FUSION,
							domain::CardSubtype::RITUAL,
							domain::CardSubtype::SYNCHRO,
							domain::CardSubtype::XYZ,
							domain::CardSubtype::LINK,
					};
					return subtypes.intersect(excludes).empty();
				}
				case domain::SummonMethod::RULE_SPECIAL:
				{
					// 规则特招总是视为正规召唤
					return true;
				}
				default: // NOLINT(clang-diagnostic-covered-switch-default)
				{
					std::unreachable();
				}
			}
		}();

		if (properly_summoned)
		{
			card_state.permanent_flags.add_with(PermanentFlag::PROPERLY_SUMMONED);
		}
	}

	auto Modify::set_state(CardInstance& card, const ScriptStatePerCard& state) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		// 已存在: 覆盖
		if (const auto it = std::ranges::find(card_state.script_states, state.key, &ScriptStatePerCard::key);
			it != card_state.script_states.end())
		{
			it->lifetime = state.lifetime;
			it->payload = state.payload;

			return;
		}

		// 保持按key升序:指纹与快照不依赖写入顺序
		const auto it = std::ranges::upper_bound(card_state.script_states, state.key, {}, &ScriptStatePerCard::key);
		card_state.script_states.insert(it, state);
	}

	auto Modify::set_state(CardInstance& card, const dsl::StateKey key, const dsl::StateLifetime lifetime, const ScriptStatePerCard::value_type value) noexcept -> void
	{
		set_state(card, {.key = key, .lifetime = lifetime, .payload = value});
	}

	auto Modify::set_state(CardInstance& card, const dsl::StateKey key, const dsl::StateLifetime lifetime, const reference_slot_type target) noexcept -> void
	{
		set_state(card, {.key = key, .lifetime = lifetime, .payload = target});
	}

	auto Modify::clear_state(CardInstance& card, const dsl::StateKey key) noexcept -> void
	{
		auto& card_state = get_card_state(card);

		std::erase_if(
			card_state.script_states,
			[key](const ScriptStatePerCard& state) noexcept -> bool
			{
				return state.key == key;
			}
		);
	}

	auto Modify::record_use(CardInstance& card, const domain::Player user, const dsl::Effect& effect) noexcept -> void
	{
		if (!effect.usage.has_value())
		{
			return;
		}

		auto& card_state = get_card_state(card);

		for (const auto kind: effect.usage->kind)
		{
			const auto it = std::ranges::find_if(
				card_state.effect_uses,
				[&effect, user, kind](const EffectUse& use) noexcept -> bool
				{
					if (use.effect != effect.index || use.kind != kind)
					{
						return false;
					}

					// 卡名/决斗维度按"使用时的玩家"分开记;实例维度不分玩家
					return !dsl::is_name_scoped(kind) || use.user == user;
				}
			);

			auto& use = [&] noexcept -> EffectUse&
			{
				if (it == card_state.effect_uses.end())
				{
					// 未记录: 增加记录
					return card_state.effect_uses.emplace_back(effect.index, kind, 0, user, card_state.face_up_generation);
				}

				// 已记录: 直接获取
				return *it;
			}();

			// ONCE_PER_CARD:表侧周期变了就等于没记过
			if (kind == dsl::UsageKind::ONCE_PER_CARD && use.generation != card_state.face_up_generation)
			{
				use.count = 0;
				use.generation = card_state.face_up_generation;
			}

			LIBASSERT_DEBUG_ASSERT(use.count < std::numeric_limits<dsl::UsageRestriction::size_type>::max());
			use.count += 1;
		}
	}

	auto Modify::revoke_use(CardInstance& card, const domain::Player user, const dsl::Effect& effect) noexcept -> void
	{
		if (!effect.usage.has_value())
		{
			return;
		}

		auto& card_state = get_card_state(card);

		for (const auto kind: effect.usage->kind)
		{
			const auto it = std::ranges::find_if(
				card_state.effect_uses,
				[&effect, user, kind](const EffectUse& use) noexcept -> bool
				{
					if (use.effect != effect.index || use.kind != kind)
					{
						return false;
					}

					return !dsl::is_name_scoped(kind) || use.user == user;
				}
			);

			// 没记录过?
			if (it == card_state.effect_uses.end())
			{
				continue;
			}

			// ONCE_PER_CARD:记录已经随表侧周期失效,不必撤回
			if (kind == dsl::UsageKind::ONCE_PER_CARD && it->generation != card_state.face_up_generation)
			{
				continue;
			}

			if (it->count > 0)
			{
				it->count -= 1;
			}
		}
	}
}
