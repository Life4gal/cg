#include <cg/execution/card_state_resolver.hpp>

#include <algorithm>
#include <ranges>

#include <cg/dsl/effect.hpp>
#include <cg/state/query.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/content/card_set.hpp>

#include <libassert/assert.hpp>

namespace cg::execution
{
	namespace
	{
		class ActiveEffectGuard
		{
		public:
			using stack_type = std::vector<const dsl::Effect*>;

		private:
			std::reference_wrapper<stack_type> stack_;

		public:
			ActiveEffectGuard(stack_type& stack, const dsl::Effect* effect) noexcept
				: stack_{stack}
			{
				stack_.get().push_back(effect);
			}

			ActiveEffectGuard(const ActiveEffectGuard&) noexcept = delete;
			auto operator=(const ActiveEffectGuard&) noexcept -> ActiveEffectGuard& = delete;
			ActiveEffectGuard(ActiveEffectGuard&&) noexcept = delete;
			auto operator=(ActiveEffectGuard&&) noexcept -> ActiveEffectGuard& = delete;

			~ActiveEffectGuard() noexcept
			{
				stack_.get().pop_back();
			}
		};
	}

	auto CardStateResolver::collect_static_modifiers(const state::CardInstance& card) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>
	{
		const state::Query query{state_};
		auto& interpreter = interpreter_.get();

		std::vector<std::reference_wrapper<const dsl::StaticModifier>> result{};
		for (const auto instance: query.instances())
		{
			const auto code = instance.get().code();
			if (!code.has_value())
			{
				continue;
			}

			const auto* script = card_set_.get().find_script(*code);
			if (script == nullptr)
			{
				continue;
			}

			// 场上里侧卡和效果被无效的卡不提供静态修饰
			if (
				(state::is_field_zone(instance) && state::is_face_down(instance)) ||
				query.effects_negated(instance)
			)
			{
				continue;
			}

			for (const auto zone = state::zone_of(instance);
			     const auto& effect: script->effects)
			{
				const auto* static_effect = std::get_if<dsl::StaticEffect>(&effect.body);
				if (
					static_effect == nullptr ||
					!static_effect->zones.contains(zone) ||
					std::ranges::find(active_effects_, &effect) != active_effects_.end()
				)
				{
					continue;
				}

				const auto applies = [&]() noexcept -> bool
				{
					const ActiveEffectGuard guard{active_effects_, &effect};
					Context static_context{instance.get().controller(), instance};

					const auto value = interpreter.evaluate_scoped(static_effect->apply_to.expression, card, static_context);
					if (!value.has_value())
					{
						return false;
					}

					if (const auto* condition = std::get_if<Boolean>(&*value);
						condition == nullptr || !static_cast<bool>(*condition))
					{
						return false;
					}

					if (!static_effect->condition.has_value())
					{
						return true;
					}

					const auto condition = interpreter.evaluate_scoped(*static_effect->condition, card, static_context);
					if (!condition.has_value())
					{
						return false;
					}

					const auto* condition_value = std::get_if<Boolean>(&*condition);
					return condition_value != nullptr && static_cast<bool>(*condition_value);
				}();

				if (!applies)
				{
					continue;
				}

				for (const auto& modifier: static_effect->modifiers)
				{
					result.emplace_back(modifier);
				}
			}
		}

		return result;
	}

	auto CardStateResolver::contains_static_modifier(const state::CardInstance& card, const utility::EnumMask<dsl::Primitive> primitives) const noexcept -> bool
	{
		const auto modifiers = collect_static_modifiers(card);

		return std::ranges::any_of(
			modifiers,
			[primitives](const dsl::Primitive primitive) noexcept -> bool
			{
				return primitives.contains(primitive);
			},
			&dsl::StaticModifier::primitive
		);
	}

	auto CardStateResolver::contains_static_modifier(const state::CardInstance& card, const dsl::Primitive primitive) const noexcept -> bool
	{
		const auto modifiers = collect_static_modifiers(card);

		return std::ranges::contains(modifiers, primitive, &dsl::StaticModifier::primitive);
	}

	auto CardStateResolver::select_static_modifier(
		const state::CardInstance& card,
		const utility::EnumMask<dsl::Primitive> primitives
	) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>
	{
		auto modifiers = collect_static_modifiers(card);

		std::erase_if(
			modifiers,
			[primitives](const std::reference_wrapper<const dsl::StaticModifier>& modifier) noexcept -> bool
			{
				return !primitives.contains(modifier.get().primitive);
			}
		);

		return modifiers;
	}

	auto CardStateResolver::select_static_modifier(const state::CardInstance& card, const dsl::Primitive primitive) const noexcept -> std::vector<std::reference_wrapper<const dsl::StaticModifier>>
	{
		return select_static_modifier(card, utility::EnumMask{primitive});
	}

	auto CardStateResolver::static_code(const state::CardInstance& card, Context& context) const noexcept -> std::optional<domain::CardCode>
	{
		auto& interpreter = interpreter_.get();

		for (const auto& modifier: collect_static_modifiers(card) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			if (modifier.primitive == dsl::Primitive::CHANGE_NAME_TO_CODE)
			{
				const auto args = interpreter.evaluate_list(modifier.args, context);
				if (!args.has_value() || args->size() != 1)
				{
					continue;
				}

				if (const auto* value = std::get_if<Integer>(&args->front());
					value != nullptr)
				{
					return static_cast<domain::CardCode>(
						static_cast<std::underlying_type_t<domain::CardCode>>(static_cast<Integer::value_type>(*value))
					);
				}

				continue;
			}

			if (modifier.primitive == dsl::Primitive::CHANGE_NAME)
			{
				const auto args = interpreter.evaluate_list(modifier.args, context);
				if (!args.has_value() || args->size() != 1)
				{
					continue;
				}

				if (const auto* value = std::get_if<Card>(&args->front());
					value != nullptr)
				{
					return static_cast<const state::CardInstance&>(*value).code();
				}
			}
		}

		return std::nullopt;
	}

	auto CardStateResolver::static_card_types(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardType>
	{
		auto& interpreter = interpreter_.get();

		// 同一个原语可能由多个效果各给一次(每张卡各算一份),所以要把所有匹配项都取出来
		utility::EnumMask<domain::CardType> result{};

		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::ADD_CARD_TYPE) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				const auto type = static_cast<std::underlying_type_t<domain::CardType>>(static_cast<Integer::value_type>(*value));
				result.add_with(static_cast<domain::CardType>(type));
			}
		}

		return result;
	}

	auto CardStateResolver::static_card_subtypes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		auto& interpreter = interpreter_.get();

		utility::EnumMask<domain::CardSubtype> result{};
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::ADD_CARD_SUBTYPE) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				const auto subtype = static_cast<std::underlying_type_t<domain::CardSubtype>>(static_cast<Integer::value_type>(*value));
				result.add_with(static_cast<domain::CardSubtype>(subtype));
			}
		}

		return result;
	}

	auto CardStateResolver::static_removed_card_subtypes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		auto& interpreter = interpreter_.get();

		utility::EnumMask<domain::CardSubtype> result{};
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::REMOVE_CARD_SUBTYPE) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				const auto subtype = static_cast<std::underlying_type_t<domain::CardSubtype>>(static_cast<Integer::value_type>(*value));
				result.add_with(static_cast<domain::CardSubtype>(subtype));
			}
		}

		return result;
	}

	auto CardStateResolver::static_attributes(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::Attribute>
	{
		auto& interpreter = interpreter_.get();

		utility::EnumMask<domain::Attribute> result{};
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::ADD_ATTRIBUTE) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				const auto attribute = static_cast<std::underlying_type_t<domain::Attribute>>(static_cast<Integer::value_type>(*value));
				result.add_with(static_cast<domain::Attribute>(attribute));
			}
		}

		return result;
	}

	auto CardStateResolver::static_level_bonus(const state::CardInstance& card, Context& context) const noexcept -> Integer::value_type
	{
		auto& interpreter = interpreter_.get();

		Integer::value_type total = 0;
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::CHANGE_LEVEL) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				total += static_cast<Integer::value_type>(*value);
			}
		}

		return total;
	}

	auto CardStateResolver::static_numeric_bonus(
		const state::CardInstance& card,
		const domain::NumericProperty property,
		Context& context
	) const noexcept -> Integer::value_type
	{
		auto& interpreter = interpreter_.get();

		Integer::value_type total = 0;
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::ADD_NUMERIC_PROPERTY) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 2)
			{
				continue;
			}

			const auto* property_value = std::get_if<Integer>(&args->operator[](0));
			const auto* amount = std::get_if<Integer>(&args->operator[](1));
			if (property_value == nullptr || amount == nullptr)
			{
				continue;
			}

			if (const auto p = static_cast<std::underlying_type_t<domain::NumericProperty>>(static_cast<Integer::value_type>(*property_value));
				static_cast<domain::NumericProperty>(p) == property)
			{
				total += static_cast<Integer::value_type>(*amount);
			}
		}

		const state::Query query{state_};

		// 持续修饰:同样按"属性+数值"叠加
		for (const auto& modifier: query.lingering_modifiers())
		{
			if (modifier.primitive != dsl::Primitive::ADD_NUMERIC_PROPERTY || modifier.args.size() != 2)
			{
				continue;
			}

			if (modifier.target.get() != card)
			{
				continue;
			}


			const auto property_value = static_cast<domain::NumericProperty>(modifier.args[0]);
			const auto amount = static_cast<Integer::value_type>(modifier.args[1]);
			if (property_value == property)
			{
				total += amount;
			}
		}

		return total;
	}

	auto CardStateResolver::static_protections(const state::CardInstance& card, Context& context) const noexcept -> utility::EnumMask<domain::Protection>
	{
		auto& interpreter = interpreter_.get();

		utility::EnumMask<domain::Protection> result{};
		for (const auto& modifier: select_static_modifier(card, dsl::Primitive::ADD_PROTECTION) | std::views::transform(&std::reference_wrapper<const dsl::StaticModifier>::get))
		{
			const auto args = interpreter.evaluate_list(modifier.args, context);
			if (!args.has_value() || args->size() != 1)
			{
				continue;
			}

			if (const auto* value = std::get_if<Integer>(&args->front());
				value != nullptr)
			{
				const auto p = static_cast<std::underlying_type_t<domain::Protection>>(static_cast<Integer::value_type>(*value));
				result.add_with(static_cast<domain::Protection>(p));
			}
		}

		return result;
	}

	CardStateResolver::CardStateResolver(const Interpreter& interpreter, const state::State& state, const content::CardSet& card_set) noexcept
		: interpreter_{interpreter},
		  state_{state},
		  card_set_{card_set} {}

	auto CardStateResolver::effective_code(const state::CardInstance& card) const noexcept -> domain::CardCode
	{
		Context context{card.controller(), card};

		if (const auto code = static_code(card, context);
			code.has_value())
		{
			return *code;
		}

		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value());
		if (!origin_code.has_value())
		{
			// 里侧?
			return {};
		}

		return *origin_code;
	}

	auto CardStateResolver::has_code(const state::CardInstance& card, const domain::CardCode code) const noexcept -> bool
	{
		if (effective_code(card) == code)
		{
			return true;
		}

		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value());
		if (!origin_code.has_value())
		{
			// 里侧?
			return false;
		}

		const auto* script = card_set_.get().find_script(*origin_code);
		return script != nullptr && std::ranges::contains(script->identity.code_list, code);
	}

	auto CardStateResolver::card_types(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardType>
	{
		Context context{card.controller(), card};

		auto result = static_card_types(card, context);
		result.add_with(origin_kind(card));

		return result;
	}

	auto CardStateResolver::contains_card_type(const state::CardInstance& card, const domain::CardType type) const noexcept -> bool
	{
		const auto result = card_types(card);
		return result.contains(type);
	}

	auto CardStateResolver::contains_card_types(const state::CardInstance& card, const utility::EnumMask<domain::CardType> types) const noexcept -> bool
	{
		const auto result = card_types(card);
		return !result.intersect(types).empty();
	}

	auto CardStateResolver::card_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		Context context{card.controller(), card};

		auto result = static_card_subtypes(card, context);
		result.unite_with(origin_card_subtypes(card));
		result.subtract_with(static_removed_card_subtypes(card, context));

		return result;
	}

	auto CardStateResolver::contains_card_subtype(const state::CardInstance& card, const domain::CardSubtype subtype) const noexcept -> bool
	{
		const auto result = card_subtypes(card);
		return result.contains(subtype);
	}

	auto CardStateResolver::contains_card_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		const auto result = card_subtypes(card);
		return !result.intersect(subtypes).empty();
	}

	auto CardStateResolver::attributes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Attribute>
	{
		Context context{card.controller(), card};

		auto result = static_attributes(card, context);
		result.add_with(origin_attribute(card));

		return result;
	}

	auto CardStateResolver::contains_attribute(const state::CardInstance& card, const domain::Attribute attribute) const noexcept -> bool
	{
		const auto result = attributes(card);
		return result.contains(attribute);
	}

	auto CardStateResolver::races(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Race>
	{
		return {origin_race(card)};
	}

	auto CardStateResolver::contains_race(const state::CardInstance& card, const domain::Race race) const noexcept -> bool
	{
		const auto result = races(card);
		return result.contains(race);
	}

	auto CardStateResolver::level(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::LevelRank>
	{
		const auto origin = origin_level(card);
		if (!origin)
		{
			return 0;
		}

		Context context{card.controller(), card};

		const auto bonus = static_level_bonus(card, context);
		return static_cast<std::underlying_type_t<domain::LevelRank>>(origin + bonus);
	}

	auto CardStateResolver::attack(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		Context context{card.controller(), card};

		const auto bonus = static_numeric_bonus(card, domain::NumericProperty::ATTACK, context);
		const auto origin = origin_attack(card);
		return static_cast<std::underlying_type_t<domain::AttackDefense>>(origin + bonus);
	}

	auto CardStateResolver::defense(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		Context context{card.controller(), card};

		const auto bonus = static_numeric_bonus(card, domain::NumericProperty::DEFENSE, context);
		const auto origin = origin_defense(card);
		return static_cast<std::underlying_type_t<domain::AttackDefense>>(origin + bonus);
	}

	auto CardStateResolver::has_archetype(const state::CardInstance& card, const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		// TODO
		return origin_has_archetype(card, archetype);
	}

	auto CardStateResolver::protections(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Protection>
	{
		Context context{card.controller(), card};

		return static_protections(card, context);
	}

	auto CardStateResolver::contains_protection(const state::CardInstance& card, const domain::Protection protection) const noexcept -> bool
	{
		const auto result = protections(card);
		return result.contains(protection);
	}

	auto CardStateResolver::contains_protections(const state::CardInstance& card, const utility::EnumMask<domain::Protection> protections) const noexcept -> bool
	{
		const auto result = this->protections(card);
		return !result.intersect(protections).empty();
	}

	auto CardStateResolver::can_attack_directly(const state::CardInstance& card) const noexcept -> bool
	{
		return contains_static_modifier(card, dsl::Primitive::CAN_ATTACK_DIRECTLY);
	}

	auto CardStateResolver::normal_summon_requirements(const domain::Player player, const state::reference_slot_type card) const noexcept -> NormalSummonRequirementList
	{
		// 规则基线:原本等级(5-6一只,7以上两只),祭品来自自己场上
		const auto level = origin_level(card);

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
		const auto* script = code.has_value() ? card_set_.get().find_script(*code) : nullptr;

		if (script != nullptr)
		{
			for (const auto& effect: script->effects)
			{
				const auto* permission = std::get_if<dsl::NormalSummonPermission>(&effect.body);
				if (permission == nullptr || std::ranges::contains(active_effects_, &effect))
				{
					continue;
				}

				if (permission->condition.has_value())
				{
					const ActiveEffectGuard guard{active_effects_, &effect};
					Context context{player, card};

					const auto value = interpreter_.get().evaluate(*permission->condition, context);
					if (!value.has_value())
					{
						// 求不出来 = 条件不成立(判定侧保守)
						continue;
					}


					if (const auto* satisfied = std::get_if<Boolean>(&*value);
						satisfied == nullptr || !*satisfied)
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
						return {.tributes = static_cast<NormalSummonRequirement::size_type>(count), .sources = sources};
					}
				) |
				std::ranges::to<NormalSummonRequirementList>();
	}

	auto CardStateResolver::origin_kind(const state::CardInstance& card) const noexcept -> domain::CardType
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return domain::CardType::MONSTER;
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return domain::CardType::MONSTER;
		}

		if (std::holds_alternative<dsl::CardIdentity::Monster>(identity->kind))
		{
			return domain::CardType::MONSTER;
		}

		if (std::holds_alternative<dsl::CardIdentity::Spell>(identity->kind))
		{
			return domain::CardType::SPELL;
		}

		return domain::CardType::TRAP;
	}

	auto CardStateResolver::origin_is_card_type(const state::CardInstance& card, const domain::CardType type) const noexcept -> bool
	{
		return origin_kind(card) == type;
	}

	auto CardStateResolver::origin_is_monster_card(const state::CardInstance& card) const noexcept -> bool
	{
		return origin_is_card_type(card, domain::CardType::MONSTER);
	}

	auto CardStateResolver::origin_is_spell_card(const state::CardInstance& card) const noexcept -> bool
	{
		return origin_is_card_type(card, domain::CardType::SPELL);
	}

	auto CardStateResolver::origin_is_trap_card(const state::CardInstance& card) const noexcept -> bool
	{
		return origin_is_card_type(card, domain::CardType::TRAP);
	}

	auto CardStateResolver::origin_card_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		return identity->subtypes;
	}

	auto CardStateResolver::origin_is_card_subtype(const state::CardInstance& card, const domain::CardSubtype subtype) const noexcept -> bool
	{
		return origin_card_subtypes(card).contains(subtype);
	}

	auto CardStateResolver::origin_is_card_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return !origin_card_subtypes(card).intersect(subtypes).empty();
	}

	auto CardStateResolver::origin_attribute(const state::CardInstance& card) const noexcept -> domain::Attribute
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return domain::Attribute::EARTH;
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return domain::Attribute::EARTH;
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return domain::Attribute::EARTH;
		}

		return monster->attribute;
	}

	auto CardStateResolver::origin_is_attribute(const state::CardInstance& card, const domain::Attribute attribute) const noexcept -> bool
	{
		return origin_attribute(card) == attribute;
	}

	auto CardStateResolver::origin_race(const state::CardInstance& card) const noexcept -> domain::Race
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return domain::Race::WARRIOR;
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return domain::Race::WARRIOR;
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return domain::Race::WARRIOR;
		}

		return monster->race;
	}

	auto CardStateResolver::origin_is_race(const state::CardInstance& card, const domain::Race race) const noexcept -> bool
	{
		return origin_race(card) == race;
	}

	auto CardStateResolver::origin_level(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::LevelRank>
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return {};
		}

		// LevelRank共用印刷栏位,没有等级的怪兽不参与等级计算
		if (!identity->subtypes.intersect({domain::CardSubtype::XYZ, domain::CardSubtype::LINK}).empty())
		{
			return 0;
		}

		return std::to_underlying(monster->level);
	}

	auto CardStateResolver::origin_is_level(const state::CardInstance& card, const std::underlying_type_t<domain::LevelRank> level) const noexcept -> bool
	{
		return level && origin_level(card) == level;
	}

	auto CardStateResolver::origin_attack(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return {};
		}

		return std::to_underlying(monster->attack);
	}

	auto CardStateResolver::origin_is_attack(const state::CardInstance& card, const std::underlying_type_t<domain::AttackDefense> attack) const noexcept -> bool
	{
		return origin_attack(card) == attack;
	}

	auto CardStateResolver::origin_defense(const state::CardInstance& card) const noexcept -> std::underlying_type_t<domain::AttackDefense>
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return {};
		}

		return std::to_underlying(monster->defense);
	}

	auto CardStateResolver::origin_is_defense(const state::CardInstance& card, const std::underlying_type_t<domain::AttackDefense> defense) const noexcept -> bool
	{
		return origin_defense(card) == defense;
	}

	auto CardStateResolver::origin_has_pendulum_scale(const state::CardInstance& card) const noexcept -> bool
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return false;
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return false;
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return false;
		}

		return monster->pendulum_scale.has_value();
	}

	auto CardStateResolver::origin_pendulum_scale(const state::CardInstance& card) const noexcept -> dsl::CardIdentity::Monster::PendulumScale
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return {};
		}

		LIBASSERT_DEBUG_ASSERT(monster->pendulum_scale.has_value(), "卡牌没有灵摆刻度");
		if (!monster->pendulum_scale.has_value())
		{
			return {};
		}

		return *monster->pendulum_scale;
	}

	auto CardStateResolver::origin_is_pendulum_scale(const state::CardInstance& card, const domain::PendulumSide side, const std::underlying_type_t<domain::PendulumScale> scale) const noexcept -> bool
	{
		if (!origin_has_pendulum_scale(card))
		{
			return false;
		}

		const auto value = origin_pendulum_scale(card);

		const auto current = side == domain::PendulumSide::LEFT ? value.left : value.right;

		return static_cast<std::underlying_type_t<domain::PendulumScale>>(current) == scale;
	}

	auto CardStateResolver::origin_has_link_marker(const state::CardInstance& card) const noexcept -> bool
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return false;
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return false;
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return false;
		}

		LIBASSERT_DEBUG_ASSERT(monster->link_marker.has_value(), "卡牌没有连接箭头");
		if (!monster->link_marker.has_value())
		{
			return false;
		}

		return monster->link_marker.has_value();
	}

	auto CardStateResolver::origin_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity->kind);
		LIBASSERT_DEBUG_ASSERT(monster != nullptr, "卡牌身份未知或不是怪兽卡");
		if (monster == nullptr)
		{
			return {};
		}

		LIBASSERT_DEBUG_ASSERT(monster->link_marker.has_value(), "卡牌没有连接箭头");
		if (!monster->link_marker.has_value())
		{
			return {};
		}

		return *monster->link_marker;
	}

	auto CardStateResolver::origin_contains_link_marker(const state::CardInstance& card, const domain::LinkMarker mark) const noexcept -> bool
	{
		return origin_contains_link_markers(card, {mark});
	}

	auto CardStateResolver::origin_contains_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> marks) const noexcept -> bool
	{
		if (!origin_has_link_marker(card))
		{
			return false;
		}

		return !origin_link_marker(card).intersect(marks).empty();
	}

	auto CardStateResolver::origin_has_archetype(const state::CardInstance& card, const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		const auto origin_code = card.code();
		LIBASSERT_DEBUG_ASSERT(origin_code.has_value(), "卡牌卡密未知,要么里侧表示,要么是BUG");
		if (!origin_code.has_value())
		{
			return {};
		}

		const auto identity = card_set_.get().find_script_identity(*origin_code);
		LIBASSERT_DEBUG_ASSERT(identity != nullptr, "卡牌身份未知,要么卡牌未加载,要么是BUG");
		if (identity == nullptr)
		{
			return {};
		}

		return std::ranges::contains(identity->archetypes, archetype);
	}
}
