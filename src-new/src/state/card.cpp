#include <cg/state/card.hpp>

#include <algorithm>
#include <cassert>

#include <libassert/assert.hpp>

namespace cg::state
{
	CardInstance::CardInstance(const domain::Player owner, const std::optional<domain::CardCode> code) noexcept
		: code_{code},
		  owner_{owner},
		  controller_{owner},
		  placement_{domain::NotExistPlacement{}},
		  // overlays_{},
		  face_up_generation_{0},
		  properly_summoned_{false},
		  token_{false},
		  cannot_attack_turn_{std::nullopt},
		  attacked_turn_{std::nullopt},
		  move_
		  {
				  //
		  },
		  summon_
		  {
				  //
		  } {}

	auto CardInstance::has_code() const noexcept -> bool
	{
		return code_.has_value();
	}

	auto CardInstance::code() const noexcept -> std::optional<domain::CardCode>
	{
		return code_;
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

	auto CardInstance::ModifyData::set_code(const domain::CardCode code) noexcept -> void
	{
		auto& instance = self();

		// 已知卡密不能被改成另一个(允许幂等设置)
		LIBASSERT_DEBUG_ASSERT(!instance.code_.has_value() || *instance.code_ == code, "不允许更改卡牌卡密");
		instance.code_ = code;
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

	auto CardInstance::ModifyData::set_summon_record(SummonRecord record, const utility::EnumMask<domain::CardSubtype> subtypes) noexcept -> void
	{
		auto& instance = self();

		instance.summon_ = std::move(record);
		instance.cannot_attack_turn_.reset();

		if (!instance.properly_summoned_)
		{
			instance.properly_summoned_ = [&] noexcept -> bool
			{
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
