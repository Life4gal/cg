#include <cg/state/card.hpp>

#include <algorithm>
#include <cassert>

#include <libassert/assert.hpp>

namespace cg::state
{
	CardInstance::CardInstance(const domain::Player owner, const Identity identity) noexcept
		: identity_{identity},
		  owner_{owner},
		  controller_{owner},
		  placement_{domain::NotExistPlacement{}},
		  // overlays_{},
		  face_up_generation_{0},
		  properly_summoned_{false},
		  token_{false},
		  cannot_attack_turn_{std::nullopt},
		  attacked_turn_{std::nullopt},
		  move_{
				  //
		  },
		  summon_{
				  //
		  } {}

	// auto CardInstance::operator==(const CardInstance& other) const noexcept -> bool
	// {
	// 	return this == &other;
	// }
	auto operator==(const CardInstance& lhs, const CardInstance& rhs) noexcept -> bool
	{
		return &lhs == &rhs;
	}

	auto CardInstance::has_identity() const noexcept -> bool
	{
		return identity_.known();
	}

	auto CardInstance::identity() const noexcept -> const Identity&
	{
		return identity_;
	}

	auto CardInstance::owner() const noexcept -> domain::Player
	{
		return owner_;
	}

	auto CardInstance::controller() const noexcept -> domain::Player
	{
		return controller_;
	}

	auto CardInstance::placement() const noexcept -> const domain::Placement&
	{
		return placement_;
	}

	auto CardInstance::origin_code() const noexcept -> domain::CardCode
	{
		LIBASSERT_DEBUG_ASSERT(has_identity(), "卡牌身份未设置,要么卡牌里侧表示,要么是BUG");

		if (has_identity())
		{
			return identity_.get()->code;
		}

		return {};
	}

	auto CardInstance::origin_kind() const noexcept -> domain::CardType
	{
		LIBASSERT_DEBUG_ASSERT(has_identity(), "卡牌身份未设置,要么卡牌里侧表示,要么是BUG");

		if (has_identity())
		{
			if (std::holds_alternative<dsl::CardIdentity::Monster>(identity_.get()->kind))
			{
				return domain::CardType::MONSTER;
			}
			if (std::holds_alternative<dsl::CardIdentity::Spell>(identity_.get()->kind))
			{
				return domain::CardType::SPELL;
			}
			if (std::holds_alternative<dsl::CardIdentity::Trap>(identity_.get()->kind))
			{
				return domain::CardType::TRAP;
			}

			std::unreachable();
		}

		return {};
	}

	auto CardInstance::origin_is_card_type(const domain::CardType type) const noexcept -> bool
	{
		return origin_kind() == type;
	}

	auto CardInstance::origin_is_monster_card() const noexcept -> bool
	{
		return origin_is_card_type(domain::CardType::MONSTER);
	}

	auto CardInstance::origin_is_spell_card() const noexcept -> bool
	{
		return origin_is_card_type(domain::CardType::SPELL);
	}

	auto CardInstance::origin_is_trap_card() const noexcept -> bool
	{
		return origin_is_card_type(domain::CardType::TRAP);
	}

	auto CardInstance::origin_card_subtypes() const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		LIBASSERT_DEBUG_ASSERT(has_identity(), "卡牌身份未设置,要么卡牌里侧表示,要么是BUG");

		if (has_identity())
		{
			return identity_.get()->subtypes;
		}

		return {};
	}

	auto CardInstance::origin_is_card_subtype(const domain::CardSubtype subtype) const noexcept -> bool
	{
		return origin_card_subtypes().contains(subtype);
	}

	auto CardInstance::origin_is_card_subtypes(const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return !origin_card_subtypes().intersect(subtypes).empty();
	}

	auto CardInstance::origin_attribute() const noexcept -> domain::Attribute
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return monster->attribute;
		}

		return {};
	}

	auto CardInstance::origin_is_attribute(const domain::Attribute attribute) const noexcept -> bool
	{
		return origin_attribute() == attribute;
	}

	auto CardInstance::origin_race() const noexcept -> domain::Race
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return monster->race;
		}

		return {};
	}

	auto CardInstance::origin_is_race(const domain::Race race) const noexcept -> bool
	{
		return origin_race() == race;
	}

	auto CardInstance::origin_level() const noexcept -> std::underlying_type_t<domain::LevelRank>
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return std::to_underlying(monster->level);
		}

		return {};
	}

	auto CardInstance::origin_is_level(const std::underlying_type_t<domain::LevelRank> level) const noexcept -> bool
	{
		return origin_level() == level;
	}

	auto CardInstance::origin_attack() const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return std::to_underlying(monster->attack);
		}

		return {};
	}

	auto CardInstance::origin_is_attack(const std::underlying_type_t<domain::AttackDefense> attack) const noexcept -> bool
	{
		return origin_attack() == attack;
	}

	auto CardInstance::origin_defense() const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return std::to_underlying(monster->defense);
		}

		return {};
	}

	auto CardInstance::origin_is_defense(const std::underlying_type_t<domain::AttackDefense> defense) const noexcept -> bool
	{
		return origin_defense() == defense;
	}

	auto CardInstance::origin_has_pendulum_scale() const noexcept -> bool
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return monster->pendulum_scale.has_value();
		}

		return false;
	}

	auto CardInstance::origin_pendulum_scale() const noexcept -> dsl::CardIdentity::Monster::PendulumScale
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			LIBASSERT_DEBUG_ASSERT(monster->pendulum_scale.has_value());

			if (monster->pendulum_scale.has_value())
			{
				return *monster->pendulum_scale;
			}
		}

		return {};
	}

	auto CardInstance::origin_is_pendulum_scale(const domain::PendulumSide side, const std::underlying_type_t<domain::PendulumScale> scale) const noexcept -> bool
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			LIBASSERT_DEBUG_ASSERT(monster->pendulum_scale.has_value());

			if (monster->pendulum_scale.has_value())
			{
				if (side == domain::PendulumSide::LEFT)
				{
					return std::to_underlying(monster->pendulum_scale->left) == scale;
				}
				if (side == domain::PendulumSide::RIGHT)
				{
					return std::to_underlying(monster->pendulum_scale->right) == scale;
				}

				std::unreachable();
			}
		}

		return false;
	}

	auto CardInstance::origin_has_link_marker() const noexcept -> bool
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			return monster->link_marker.has_value();
		}

		return false;
	}

	auto CardInstance::origin_link_marker() const noexcept -> utility::EnumMask<domain::LinkMarker>
	{
		LIBASSERT_DEBUG_ASSERT(origin_is_monster_card());

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity_.get()->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr);

		if (monster != nullptr)
		{
			LIBASSERT_DEBUG_ASSERT(monster->link_marker.has_value());

			if (monster->link_marker.has_value())
			{
				return *monster->link_marker;
			}
		}

		return {};
	}

	auto CardInstance::origin_contains_link_marker(const domain::LinkMarker mark) const noexcept -> bool
	{
		const auto o = origin_link_marker();
		return o.contains(mark);
	}

	auto CardInstance::origin_contains_link_marker(const utility::EnumMask<domain::LinkMarker> marks) const noexcept -> bool
	{
		const auto o = origin_link_marker();
		return !o.intersect(marks).empty();
	}

	auto CardInstance::origin_has_archetype(const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		LIBASSERT_DEBUG_ASSERT(has_identity());
		return std::ranges::contains(identity_.get()->archetypes, archetype);
	}

	auto CardInstance::overlays() const noexcept -> const reference_slots_type&
	{
		// 卡牌里侧表示不影响超量素材
		return overlays_;
	}

	auto CardInstance::face_up_generation() const noexcept -> std::uint32_t
	{
		return face_up_generation_;
	}

	auto CardInstance::properly_summoned() const noexcept -> bool
	{
		return properly_summoned_;
	}

	auto CardInstance::is_token() const noexcept -> bool
	{
		return token_;
	}

	auto CardInstance::cannot_attack(const domain::TurnId turn_id) const noexcept -> bool
	{
		return cannot_attack_turn_.has_value() && *cannot_attack_turn_ == turn_id;
	}

	auto CardInstance::has_attacked(const domain::TurnId turn_id) const noexcept -> bool
	{
		return attacked_turn_.has_value() && *attacked_turn_ == turn_id;
	}

	auto CardInstance::move_provenance() const noexcept -> const MoveProvenance&
	{
		return move_;
	}

	auto CardInstance::summon_record() const noexcept -> const SummonRecord&
	{
		return summon_;
	}

	CardInstance::ModifyData::ModifyData(CardInstance& card) noexcept
		: card{card} {}

	auto CardInstance::ModifyData::self() noexcept -> CardInstance&
	{
		// 静默诸如`将成员函数设为const`的提示/警告
		std::ignore = this;

		return card.get();
	}

	auto CardInstance::ModifyData::set_identity(const dsl::CardIdentity& identity) noexcept -> void
	{
		auto& instance = self();

		// 已知身份不能被改成另一个身份(允许幂等设置)
		LIBASSERT_DEBUG_ASSERT(!instance.identity_.known() || instance.identity_.get() == &identity, "不允许更改卡牌身份");
		instance.identity_ = Identity{identity};
	}

	auto CardInstance::ModifyData::set_controller(const domain::Player controller) noexcept -> void
	{
		auto& instance = self();

		instance.controller_ = controller;
	}

	auto CardInstance::ModifyData::set_placement(const domain::Placement placement) noexcept -> void
	{
		auto& instance = self();

		const auto old_placement = instance.placement_;
		const auto& new_placement = placement;

		// 其实还可以检查新的表示形式是否是里侧,如果是将身份设置为nullptr
		// 不过统一调用风格(设置为表侧表示时还是要设置一次身份),这里也不如此做(而是也通过设置身份控制)

		// 表侧存在周期结束:离场或从表侧翻到里侧
		// 单纯的攻守表示变化、区域移动或控制权转移不结束周期
		if (
			domain::is_on_field(old_placement) &&
			(!domain::is_on_field(new_placement) || (domain::is_face_up(old_placement) && !domain::is_face_up(new_placement)))
		)
		{
			instance.face_up_generation_ += 1;
		}

		instance.placement_ = new_placement;
		if (const auto zone = domain::zone_of(new_placement); zone == domain::Zone::DECK || zone == domain::Zone::EXTRA_DECK || zone == domain::Zone::HAND)
		{
			// 返回卡组/额外卡组/手牌后不再视为正规召唤过
			instance.properly_summoned_ = false;
		}

		if (const auto zone = domain::zone_of(new_placement);
			zone != domain::Zone::MONSTER && zone != domain::Zone::EXTRA_MONSTER && zone != domain::Zone::SPELL_TRAP && zone != domain::Zone::FIELD_SPELL)
		{
			// 移动到非场上区域重置状态

			// 重置不可攻击
			instance.cannot_attack_turn_.reset();
		}
	}

	auto CardInstance::ModifyData::add_overlay(const CardInstance& material) noexcept -> void
	{
		auto& instance = self();

		instance.overlays_.emplace_back(std::ref(material));
	}

	auto CardInstance::ModifyData::remove_overlay(const CardInstance& material) noexcept -> bool
	{
		auto& instance = self();

		return std::erase(instance.overlays_, std::ref(material)) != 0;
	}

	auto CardInstance::ModifyData::prevent_attack(const domain::TurnId turn_id) noexcept -> void
	{
		auto& instance = self();

		instance.cannot_attack_turn_ = turn_id;
	}

	auto CardInstance::ModifyData::mark_attacked(const domain::TurnId turn_id) noexcept -> void
	{
		auto& instance = self();

		instance.attacked_turn_ = turn_id;
	}

	auto CardInstance::ModifyData::set_move_provenance(const MoveProvenance& provenance) noexcept -> void
	{
		auto& instance = self();

		instance.move_ = provenance;
	}

	auto CardInstance::ModifyData::set_summon_record(SummonRecord record) noexcept -> void
	{
		auto& instance = self();

		instance.summon_ = std::move(record);
		instance.cannot_attack_turn_.reset();

		if (!instance.properly_summoned_)
		{
			instance.properly_summoned_ = [&] noexcept -> bool
			{
				const auto subtypes = instance.origin_card_subtypes();

				switch (instance.summon_.method)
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
		}
	}
}
