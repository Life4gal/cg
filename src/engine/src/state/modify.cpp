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
		LingeringModifierList new_lingering_modifiers,
		State::summon_limits_type new_summon_limits
	) noexcept -> void
	{
		const auto data = get_data();
		auto& turn_id = data.turn_id.get();
		auto& hidden_data = data.hidden_data.get();
		auto& player_states = data.player_states.get();
		auto& lingering_modifiers = data.lingering_modifiers.get();
		auto& limited_special_summons = data.limited_special_summons.get();

		turn_id = new_turn_id;
		hidden_data = new_hidden_data;
		player_states = std::move(new_player_states);
		lingering_modifiers = std::move(new_lingering_modifiers);
		limited_special_summons = std::move(new_summon_limits);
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

			return;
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

	auto Modify::record_summon_procedure(const domain::Player player, const domain::CardCode code) noexcept -> void
	{
		const auto data = get_data();
		auto& summons = data.limited_special_summons.get();
		auto& summon = summons[std::to_underlying(player)];

		summon.push_back(code);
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

		const auto left_field = domain::is_field_zone(old_placement) && !domain::is_field_zone(new_placement);
		const auto turned_face_down = domain::is_field_zone(old_placement) && domain::is_face_up(old_placement) && domain::is_face_down(new_placement);

		// 翻面、转移控制权和怪兽区之间移动不切断效果关联
		const auto changed_zone =
				domain::zone_of(old_placement) != domain::zone_of(new_placement) &&
				!(domain::is_monster_zone(old_placement) && domain::is_monster_zone(new_placement)) &&
				!(domain::is_backrow_zone(old_placement) && domain::is_backrow_zone(new_placement));
		if (changed_zone)
		{
			card_state.generation += 1;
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

		// 同一张卡离开墓地再送墓时,也不能沿用上一次留在墓地时的次数
		if (changed_zone || turned_face_down)
		{
			std::erase_if(
				card_state.effect_uses,
				[](const EffectUse& use) noexcept -> bool
				{
					return use.kind == dsl::UsageKind::ONCE_PER_CARD;
				}
			);
		}

		if (left_field || turned_face_down)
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

	auto Modify::record_move(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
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
	}

	auto Modify::place_in_graveyard(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> void
	{
		record_move(card, reason);

		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::GRAVEYARD);
		const domain::GraveyardPlacement placement{.index = static_cast<domain::GraveyardPlacement::size_type>(index)};
		place(card, card.owner(), placement, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::release_overlays(CardInstance& card) noexcept -> void
	{
		auto& card_state = get_card_state(card);
		auto& overlays = card_state.overlays;

		if (overlays.empty() || is_monster_zone(card))
		{
			return;
		}

		// 附属卡不占场地槽位,逐张放入墓地时宿主的列表保持不变
		for (const auto material: overlays)
		{
			place_in_graveyard(acquire(material), {domain::Reason::RULE});
		}

		overlays.clear();
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::Placement placement
	) noexcept -> bool
	{
		if (zone_of(card) == domain::Zone::OVERLAY)
		{
			return false;
		}

		record_move(card, reason);
		this->place(card, controller, placement);

		release_overlays(card);
		return true;
	}

	auto Modify::move_to(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::AnyBagPlacement placement,
		const domain::ReturnDeckPlacement rdp
	) noexcept -> bool
	{
		if (zone_of(card) == domain::Zone::OVERLAY)
		{
			return false;
		}

		record_move(card, reason);
		this->place(card, controller, placement, rdp);

		release_overlays(card);
		return true;
	}

	auto Modify::move_to_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> bool
	{
		return move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::BOTTOM);
	}

	auto Modify::move_to_deck_top(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> bool
	{
		return move_to(card, card.owner(), reason, domain::DeckPlacement{}, domain::ReturnDeckPlacement::TOP);
	}

	auto Modify::move_to_extra_deck(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> bool
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::EXTRA_DECK);
		const domain::ExtraDeckPlacement placement{.index = static_cast<domain::ExtraDeckPlacement::size_type>(index), .position = position};

		return move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_hand(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> bool
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::HAND);
		const domain::HandPlacement placement{.index = static_cast<domain::HandPlacement::size_type>(index), .position = position};

		return move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_graveyard(CardInstance& card, const utility::EnumMask<domain::Reason> reason) noexcept -> bool
	{
		if (zone_of(card) == domain::Zone::OVERLAY)
		{
			return false;
		}

		place_in_graveyard(card, reason);
		release_overlays(card);
		return true;
	}

	auto Modify::move_to_banished(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::Position position) noexcept -> bool
	{
		const auto data = get_data();
		const auto& field = data.field.get();

		const auto index = field.count_zone_card(card.owner(), domain::Zone::BANISHED);
		const domain::BanishedPlacement placement{.index = static_cast<domain::BanishedPlacement::size_type>(index), .position = position};

		return move_to(card, card.owner(), reason, placement);
	}

	auto Modify::move_to_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::MonsterPlacement placement) noexcept -> bool
	{
		return move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_monster(
		CardInstance& card,
		const domain::Player controller,
		const utility::EnumMask<domain::Reason> reason,
		const domain::MonsterPlacement placement
	) noexcept -> bool
	{
		return move_to(card, controller, reason, placement);
	}

	auto Modify::move_to_extra_monster(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::ExtraMonsterPlacement placement) noexcept -> bool
	{
		return move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_spell_trap(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::SpellTrapPlacement placement) noexcept -> bool
	{
		return move_to(card, card.controller(), reason, placement);
	}

	auto Modify::move_to_field_spell(CardInstance& card, const utility::EnumMask<domain::Reason> reason, const domain::FieldSpellPlacement placement) noexcept -> bool
	{
		return move_to(card, card.controller(), reason, placement);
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

		for (auto& used: data.limited_special_summons.get())
		{
			used.clear();
		}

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
		LIBASSERT_DEBUG_ASSERT(is_field_zone(card));

		const auto flipped = is_face_down(card);

		// 只改表示形式,保留原区域和格位,无需从场上取下再放回
		auto placement = card.placement();
		std::visit(
			[position](auto& current) noexcept -> void
			{
				if constexpr (requires { current.position; })
				{
					current.position = position;
				}
			},
			placement
		);
		apply_placement(card, placement);

		return flipped && is_face_up(card);
	}

	auto Modify::flip_summon(CardInstance& card) noexcept -> bool
	{
		// 反转召唤只改变表示,保留共享额外怪兽区的原格
		change_position(card, domain::Position::FACE_UP_ATTACK);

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

	auto Modify::attach_overlays(CardInstance& host, const reference_slots_type& materials) noexcept -> bool
	{
		const auto data = get_data();
		const auto& instances = data.instances.get();
		const auto& field = data.field.get();

		if (
			materials.empty() ||
			!std::ranges::contains(instances, host) ||
			(!is_monster_zone(host) && domain::zone_of(host.placement()) != domain::Zone::EXTRA_DECK)
		)
		{
			return false;
		}

		for (auto it = materials.begin(); it != materials.end(); ++it)
		{
			const auto& card = it->get();
			if (
				&card == &host ||
				!card.code().has_value() ||
				!is_monster_zone(card) ||
				field.select_location_card(card.controller(), domain::location_of(card.placement())) != &card ||
				std::ranges::find(materials.begin(), it, *it) != it
			)
			{
				return false;
			}
		}

		auto& card_state = get_card_state(host);
		auto& overlays = card_state.overlays;

		for (const auto material: materials)
		{
			auto& material_card_state = get_card_state(acquire(material));
			auto& material_overlays = material_card_state.overlays;

			// 先转移旧素材,否则原宿主离开怪兽区时 move_to 会将这些素材按规则送墓
			if (!material_overlays.empty())
			{
				overlays.append_range(material_overlays);
				material_overlays.clear();
			}
			move_to(acquire(material), material.get().owner(), {domain::Reason::XYZ}, domain::OverlayPlacement{});

			overlays.push_back(material);
		}

		return true;
	}

	auto Modify::detach_overlay(CardInstance& host, CardInstance& material) noexcept -> bool
	{
		const auto data = get_data();
		const auto& instances = data.instances.get();

		if (
			!is_monster_zone(host) ||
			zone_of(material) != domain::Zone::OVERLAY ||
			!std::ranges::contains(instances, host)
		)
		{
			return false;
		}

		auto& card_state = get_card_state(host);
		auto& overlays = card_state.overlays;

		const auto found = std::ranges::find(overlays, material);
		if (found == overlays.end())
		{
			return false;
		}

		// 附属关系由 attach_overlays 和快照加载保证唯一,普通移动不能取出素材
		overlays.erase(found);
		place_in_graveyard(material, {domain::Reason::COST});
		return true;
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

	auto Modify::record_use(const CardRelation& source, const domain::Player user, const dsl::Effect& effect) noexcept -> void
	{
		if (!effect.usage.has_value())
		{
			return;
		}

		auto& card_state = get_card_state(acquire(source.card()));

		for (const auto kind: effect.usage->persistent_kinds())
		{
			// 来源可能已作为代价移动,不能把原来的次数记到新位置
			if (kind == dsl::UsageKind::ONCE_PER_CARD && !source.related())
			{
				continue;
			}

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
					return card_state.effect_uses.emplace_back(effect.index, kind, 0, user, 0);
				}

				// 已记录: 直接获取
				return *it;
			}();

			LIBASSERT_DEBUG_ASSERT(use.count < std::numeric_limits<dsl::UsageRestriction::size_type>::max());
			use.count += 1;
			if (kind == dsl::UsageKind::ONCE_PER_CARD && effect.usage->verb != dsl::RestrictionVerb::USE)
			{
				use.pending += 1;
			}
		}
	}

	auto Modify::finish_use(CardInstance& card, const domain::Player user, const dsl::Effect& effect, const bool revoke) noexcept -> void
	{
		if (!effect.usage.has_value())
		{
			return;
		}

		auto& card_state = get_card_state(card);

		for (const auto kind: effect.usage->persistent_kinds())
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

			// 新环先确认,旧环跨过了重置时,新记录即使存在也已没有待确认次数
			if (kind == dsl::UsageKind::ONCE_PER_CARD)
			{
				if (it->pending == 0)
				{
					continue;
				}
				it->pending -= 1;
			}

			if (revoke && it->count > 0)
			{
				it->count -= 1;
			}
		}
	}
}
