#include <cg/execution/card_state_resolver.hpp>

#include <algorithm>
#include <limits>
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
		[[nodiscard]] constexpr auto saturating_add(const Integer::value_type value, const Integer::value_type amount) noexcept -> Integer::value_type
		{
			using limits = std::numeric_limits<Integer::value_type>;

			if (amount > 0 && value > limits::max() - amount)
			{
				return limits::max();
			}
			if (amount < 0 && value < limits::min() - amount)
			{
				return limits::min();
			}

			return value + amount;
		}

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

	template<typename Visitor>
		requires std::is_invocable_v<Visitor, dsl::Primitive, const std::vector<Value>&>
	auto CardStateResolver::visit_static_modifiers(const state::CardInstance& card, const utility::EnumMask<dsl::Primitive> filter, Visitor visitor) const noexcept -> void
	{
		const state::Query query{state_};
		auto& interpreter = interpreter_.get();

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

				const auto matches = [filter](const dsl::StaticModifier& modifier) noexcept -> bool
				{
					return filter.contains(modifier.primitive);
				};

				if (std::ranges::none_of(static_effect->modifiers, matches))
				{
					continue;
				}

				const ActiveEffectGuard guard{active_effects_, &effect};
				const auto applies = [&]() noexcept -> bool
				{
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
					if (!matches(modifier))
					{
						continue;
					}

					Context context{instance.get().controller(), instance};
					if (const auto args = interpreter.evaluate_list(modifier.args, context);
						args.has_value())
					{
						std::invoke(visitor, modifier.primitive, *args);
					}
				}
			}
		}
	}

	template<typename Enum>
	auto CardStateResolver::static_flags(const state::CardInstance& card, const dsl::Primitive primitive) const noexcept -> utility::EnumMask<Enum>
	{
		utility::EnumMask<Enum> result{};
		this->visit_static_modifiers(
			card,
			{primitive},
			[&](dsl::Primitive, const std::vector<Value>& args) noexcept -> void
			{
				if (const auto* value = args.size() == 1 ? std::get_if<Integer>(&args.front()) : nullptr)
				{
					result.add_with(static_cast<Enum>(value->value()));
				}
			}
		);

		return result;
	}

	auto CardStateResolver::find_identity(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity*
	{
		const auto code = card.code();
		if (!code.has_value())
		{
			return nullptr;
		}

		return card_set_.get().find_script_identity(*code);
	}

	auto CardStateResolver::query_base_numeric_property(
		const state::CardInstance& card,
		const domain::BaseNumericProperty property,
		const bool effective
	) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		using value_type = std::underlying_type_t<domain::AttackDefense>;
		const auto* monster = origin_monster_kind(card);
		if (!monster)
		{
			return std::nullopt;
		}

		const auto* field = property == domain::BaseNumericProperty::ATTACK ? &monster->attack : monster->defense();
		if (!field)
		{
			return std::nullopt;
		}

		// 只有怪兽区内的问号才按 0 起算。不存在的属性不参与修饰。
		const auto* printed = std::get_if<domain::AttackDefense>(field);
		if (!state::is_monster_zone(card))
		{
			return printed ? std::optional{std::to_underlying(*printed)} : std::nullopt;
		}

		// 先按来源和脚本顺序应用静态修饰,再按登记顺序应用限时修饰。
		const auto apply = [&](const dsl::Primitive primitive, const Integer::value_type key, Integer::value_type value) noexcept -> Integer::value_type
		{
			const auto update = [&](const Integer::value_type amount) noexcept -> void
			{
				if (primitive == dsl::Primitive::SET_BASE_NUMERIC_PROPERTY)
				{
					value = amount;
				}
				else
				{
					value = saturating_add(value, amount);
				}
			};

			visit_static_modifiers(
				card,
				{primitive},
				[&](dsl::Primitive, const std::vector<Value>& args) noexcept -> void
				{
					if (args.size() != 2)
					{
						return;
					}

					const auto* item = std::get_if<Integer>(&args[0]);
					const auto* amount = std::get_if<Integer>(&args[1]);
					if (item && item->value() == key && amount)
					{
						update(amount->value());
					}
				}
			);

			for (const state::Query query{state_};
			     const auto& modifier: query.lingering_modifiers())
			{
				if (
					modifier.primitive == primitive &&
					modifier.target == card &&
					modifier.args.size() == 2 &&
					modifier.args[0] == key
				)
				{
					update(modifier.args[1]);
				}
			}

			return std::clamp<Integer::value_type>(value, 0, std::numeric_limits<value_type>::max());
		};

		const auto base = apply(dsl::Primitive::SET_BASE_NUMERIC_PROPERTY, std::to_underlying(property), printed ? std::to_underlying(*printed) : 0);
		if (!effective)
		{
			return static_cast<value_type>(base);
		}

		const auto effective_value = apply(
			dsl::Primitive::ADD_NUMERIC_PROPERTY,
			std::to_underlying(property == domain::BaseNumericProperty::ATTACK ? domain::NumericProperty::ATTACK : domain::NumericProperty::DEFENSE),
			base
		);
		return static_cast<value_type>(effective_value);
	}

	CardStateResolver::CardStateResolver(const Interpreter& interpreter, const state::State& state, const content::CardSet& card_set) noexcept
		: interpreter_{interpreter},
		  state_{state},
		  card_set_{card_set} {}

	// ReSharper disable once CppMemberFunctionMayBeStatic
	auto CardStateResolver::printed_code(const state::CardInstance& card) const noexcept -> domain::CardCode
	{
		const auto code = card.code();
		LIBASSERT_ASSERT(code.has_value(), "读取卡密需要已知的卡牌实例");

		return *code;
	}

	auto CardStateResolver::printed_kind(const state::CardInstance& card) const noexcept -> domain::CardType
	{
		const auto* identity = find_identity(card);
		LIBASSERT_ASSERT(identity != nullptr, "读取卡牌主类型需要已加载的卡牌定义");

		return static_cast<domain::CardType>(identity->kind.index());
	}

	auto CardStateResolver::printed_is_kind(const state::CardInstance& card, const domain::CardType type) const noexcept -> bool
	{
		const auto* identity = find_identity(card);

		return identity && static_cast<domain::CardType>(identity->kind.index()) == type;
	}

	auto CardStateResolver::printed_monster_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Monster*
	{
		const auto* identity = find_identity(card);

		return identity ? std::get_if<dsl::CardIdentity::Monster>(&identity->kind) : nullptr;
	}

	auto CardStateResolver::printed_monster_attribute(const state::CardInstance& card) const noexcept -> std::optional<domain::Attribute>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		return monster->attribute;
	}

	auto CardStateResolver::printed_monster_race(const state::CardInstance& card) const noexcept -> std::optional<domain::Race>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		return monster->race;
	}

	auto CardStateResolver::printed_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		const auto* attack_value = std::get_if<domain::AttackDefense>(&monster->attack);
		if (attack_value == nullptr)
		{
			return std::nullopt;
		}

		return std::to_underlying(*attack_value);
	}

	auto CardStateResolver::printed_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		const auto* defense = monster->defense();
		if (defense == nullptr)
		{
			return std::nullopt;
		}

		const auto* defense_value = std::get_if<domain::AttackDefense>(defense);
		if (defense_value == nullptr)
		{
			return std::nullopt;
		}

		return std::to_underlying(*defense_value);
	}

	auto CardStateResolver::printed_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		const auto* leveled = monster->leveled();
		if (leveled == nullptr)
		{
			return std::nullopt;
		}

		return std::to_underlying(leveled->level);
	}

	auto CardStateResolver::printed_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		const auto* xyz = monster->xyz();
		if (xyz == nullptr)
		{
			return std::nullopt;
		}

		return std::to_underlying(xyz->rank);
	}

	auto CardStateResolver::printed_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return std::nullopt;
		}

		const auto* pendulum_scale = monster->pendulum_scale();
		if (pendulum_scale == nullptr)
		{
			return std::nullopt;
		}

		return *pendulum_scale;
	}

	auto CardStateResolver::printed_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>
	{
		const auto* monster = printed_monster_kind(card);
		if (monster == nullptr)
		{
			return {};
		}

		const auto* link = monster->link();
		if (link == nullptr)
		{
			return {};
		}

		return link->link_markers;
	}

	auto CardStateResolver::printed_monster_contains_link_marker(const state::CardInstance& card, const domain::LinkMarker marker) const noexcept -> bool
	{
		return printed_monster_link_marker(card).contains(marker);
	}

	auto CardStateResolver::printed_monster_contains_any_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return !printed_monster_link_marker(card).intersect(markers).empty();
	}

	auto CardStateResolver::printed_monster_contains_all_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return printed_monster_link_marker(card).intersect(markers) == markers;
	}

	auto CardStateResolver::printed_spell_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Spell*
	{
		const auto* identity = find_identity(card);

		return identity ? std::get_if<dsl::CardIdentity::Spell>(&identity->kind) : nullptr;
	}

	auto CardStateResolver::printed_trap_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Trap*
	{
		const auto* identity = find_identity(card);

		return identity ? std::get_if<dsl::CardIdentity::Trap>(&identity->kind) : nullptr;
	}

	auto CardStateResolver::printed_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		const auto* identity = find_identity(card);

		return identity ? identity->subtypes : utility::EnumMask<domain::CardSubtype>{};
	}

	auto CardStateResolver::printed_contains_subtype(const state::CardInstance& card, const domain::CardSubtype subtype) const noexcept -> bool
	{
		const auto printed = printed_subtypes(card);

		return printed.contains(subtype);
	}

	auto CardStateResolver::printed_contains_any_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		const auto printed = printed_subtypes(card);

		return !printed.intersect(subtypes).empty();
	}

	auto CardStateResolver::printed_contains_all_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		const auto printed = printed_subtypes(card);

		return printed.intersect(subtypes) == subtypes;
	}

	auto CardStateResolver::printed_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&
	{
		const static dsl::CardIdentity::archetypes_type empty{};

		const auto* identity = find_identity(card);
		return identity ? identity->archetypes : empty;
	}

	auto CardStateResolver::printed_contains_archetype(const state::CardInstance& card, const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		const auto& printed = printed_archetypes(card);

		return std::ranges::contains(printed, archetype);
	}

	auto CardStateResolver::printed_contains_any_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		const auto& printed = printed_archetypes(card);

		return std::ranges::any_of(
			archetypes,
			[&printed](const dsl::ArchetypeId& archetype) noexcept -> bool
			{
				return std::ranges::contains(printed, archetype);
			}
		);
	}

	auto CardStateResolver::printed_contains_all_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		const auto& printed = printed_archetypes(card);

		return std::ranges::all_of(
			archetypes,
			[&printed](const dsl::ArchetypeId& archetype) noexcept -> bool
			{
				return std::ranges::contains(printed, archetype);
			}
		);
	}

	auto CardStateResolver::printed_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&
	{
		const static dsl::CardIdentity::code_list_type empty{};

		const auto* identity = find_identity(card);
		return identity ? identity->code_list : empty;
	}

	auto CardStateResolver::printed_contains_code(const state::CardInstance& card, const domain::CardCode code) const noexcept -> bool
	{
		return card.code() == code || std::ranges::contains(printed_code_list(card), code);
	}

	auto CardStateResolver::printed_contains_any_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		const auto primary = card.code();
		const auto& additional = printed_code_list(card);

		return std::ranges::any_of(
			codes,
			[&](const domain::CardCode code) noexcept
			{
				return primary == code || std::ranges::contains(additional, code);
			}
		);
	}

	auto CardStateResolver::printed_contains_all_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		const auto primary = card.code();
		const auto& additional = printed_code_list(card);

		return std::ranges::all_of(
			codes,
			[&](const domain::CardCode code) noexcept
			{
				return primary == code || std::ranges::contains(additional, code);
			}
		);
	}

	auto CardStateResolver::origin_code(const state::CardInstance& card) const noexcept -> domain::CardCode
	{
		return printed_code(card);
	}

	auto CardStateResolver::origin_kind(const state::CardInstance& card) const noexcept -> domain::CardType
	{
		return printed_kind(card);
	}

	auto CardStateResolver::origin_is_kind(const state::CardInstance& card, const domain::CardType type) const noexcept -> bool
	{
		return printed_is_kind(card, type);
	}

	auto CardStateResolver::origin_monster_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Monster*
	{
		return printed_monster_kind(card);
	}

	auto CardStateResolver::origin_monster_attribute(const state::CardInstance& card) const noexcept -> std::optional<domain::Attribute>
	{
		return printed_monster_attribute(card);
	}

	auto CardStateResolver::origin_monster_race(const state::CardInstance& card) const noexcept -> std::optional<domain::Race>
	{
		return printed_monster_race(card);
	}

	auto CardStateResolver::origin_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		return query_base_numeric_property(card, domain::BaseNumericProperty::ATTACK, false);
	}

	auto CardStateResolver::origin_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		return query_base_numeric_property(card, domain::BaseNumericProperty::DEFENSE, false);
	}

	auto CardStateResolver::origin_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		return printed_monster_level(card);
	}

	auto CardStateResolver::origin_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		return printed_monster_rank(card);
	}

	auto CardStateResolver::origin_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>
	{
		return printed_monster_pendulum_scale(card);
	}

	auto CardStateResolver::origin_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>
	{
		return printed_monster_link_marker(card);
	}

	auto CardStateResolver::origin_monster_contains_link_marker(const state::CardInstance& card, const domain::LinkMarker marker) const noexcept -> bool
	{
		return printed_monster_contains_link_marker(card, marker);
	}

	auto CardStateResolver::origin_monster_contains_any_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return printed_monster_contains_any_link_markers(card, markers);
	}

	auto CardStateResolver::origin_monster_contains_all_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return printed_monster_contains_all_link_markers(card, markers);
	}

	auto CardStateResolver::origin_spell_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Spell*
	{
		return printed_spell_kind(card);
	}

	auto CardStateResolver::origin_trap_kind(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::Trap*
	{
		return printed_trap_kind(card);
	}

	auto CardStateResolver::origin_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		return printed_subtypes(card);
	}

	auto CardStateResolver::origin_contains_subtype(const state::CardInstance& card, const domain::CardSubtype subtype) const noexcept -> bool
	{
		return printed_contains_subtype(card, subtype);
	}

	auto CardStateResolver::origin_contains_any_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return printed_contains_any_subtypes(card, subtypes);
	}

	auto CardStateResolver::origin_contains_all_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return printed_contains_all_subtypes(card, subtypes);
	}

	auto CardStateResolver::origin_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&
	{
		return printed_archetypes(card);
	}

	auto CardStateResolver::origin_contains_archetype(const state::CardInstance& card, const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		return printed_contains_archetype(card, archetype);
	}

	auto CardStateResolver::origin_contains_any_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		return printed_contains_any_archetypes(card, archetypes);
	}

	auto CardStateResolver::origin_contains_all_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		return printed_contains_all_archetypes(card, archetypes);
	}

	auto CardStateResolver::origin_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&
	{
		return printed_code_list(card);
	}

	auto CardStateResolver::origin_contains_code(const state::CardInstance& card, const domain::CardCode code) const noexcept -> bool
	{
		return printed_contains_code(card, code);
	}

	auto CardStateResolver::origin_contains_any_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		return printed_contains_any_codes(card, codes);
	}

	auto CardStateResolver::origin_contains_all_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		return printed_contains_all_codes(card, codes);
	}

	auto CardStateResolver::effective_code(const state::CardInstance& card) const noexcept -> domain::CardCode
	{
		std::optional<domain::CardCode> code;
		visit_static_modifiers(
			card,
			{dsl::Primitive::CHANGE_NAME, dsl::Primitive::CHANGE_NAME_TO_CODE},
			[&](const dsl::Primitive primitive, const std::vector<Value>& args) noexcept -> void
			{
				if (code.has_value() || args.size() != 1)
				{
					return;
				}

				if (primitive == dsl::Primitive::CHANGE_NAME_TO_CODE)
				{
					if (const auto* value = std::get_if<Integer>(&args.front()))
					{
						code = static_cast<domain::CardCode>(value->value());
					}
				}
				else if (const auto* other = std::get_if<Card>(&args.front()))
				{
					code = other->instance().code();
				}
			}
		);

		return code ? *code : origin_code(card);
	}

	auto CardStateResolver::effective_kind(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardType>
	{
		auto result = static_flags<domain::CardType>(card, dsl::Primitive::ADD_CARD_TYPE);
		if (const auto* identity = find_identity(card))
		{
			result.add_with(static_cast<domain::CardType>(identity->kind.index()));
		}

		return result;
	}

	auto CardStateResolver::effective_contains_kind(const state::CardInstance& card, const domain::CardType type) const noexcept -> bool
	{
		return effective_kind(card).contains(type);
	}

	auto CardStateResolver::effective_contains_any_kind(const state::CardInstance& card, const utility::EnumMask<domain::CardType> types) const noexcept -> bool
	{
		return !effective_kind(card).intersect(types).empty();
	}

	auto CardStateResolver::effective_monster_attribute(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Attribute>
	{
		const auto origin = origin_monster_attribute(card);
		if (!origin.has_value())
		{
			return {};
		}

		auto result = static_flags<domain::Attribute>(card, dsl::Primitive::ADD_ATTRIBUTE);
		result.add_with(*origin);

		return result;
	}

	auto CardStateResolver::effective_monster_contains_attribute(const state::CardInstance& card, const domain::Attribute attribute) const noexcept -> bool
	{
		return effective_monster_attribute(card).contains(attribute);
	}

	auto CardStateResolver::effective_monster_race(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Race>
	{
		const auto race = origin_monster_race(card);
		if (!race.has_value())
		{
			return {};
		}

		return {*race};
	}

	auto CardStateResolver::effective_monster_attack(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		return query_base_numeric_property(card, domain::BaseNumericProperty::ATTACK, true);
	}

	auto CardStateResolver::effective_monster_defense(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::AttackDefense>>
	{
		return query_base_numeric_property(card, domain::BaseNumericProperty::DEFENSE, true);
	}

	auto CardStateResolver::effective_monster_level(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		const auto origin = origin_monster_level(card);
		if (!origin.has_value())
		{
			return std::nullopt;
		}

		Integer::value_type level = *origin;
		visit_static_modifiers(
			card,
			{dsl::Primitive::CHANGE_LEVEL},
			[&](dsl::Primitive, const std::vector<Value>& args) noexcept -> void
			{
				if (const auto* delta = args.size() == 1 ? std::get_if<Integer>(&args.front()) : nullptr)
				{
					level = saturating_add(level, delta->value());
				}
			}
		);

		return static_cast<std::underlying_type_t<domain::LevelRank>>(
			std::clamp<Integer::value_type>(
				level,
				*origin == 0 ? 0 : 1,
				std::numeric_limits<std::underlying_type_t<domain::LevelRank>>::max()
			)
		);
	}

	auto CardStateResolver::effective_monster_rank(const state::CardInstance& card) const noexcept -> std::optional<std::underlying_type_t<domain::LevelRank>>
	{
		return origin_monster_rank(card);
	}

	auto CardStateResolver::effective_monster_pendulum_scale(const state::CardInstance& card) const noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>
	{
		return origin_monster_pendulum_scale(card);
	}

	auto CardStateResolver::effective_monster_link_marker(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::LinkMarker>
	{
		return origin_monster_link_marker(card);
	}

	auto CardStateResolver::effective_monster_contains_link_marker(const state::CardInstance& card, const domain::LinkMarker marker) const noexcept -> bool
	{
		return origin_monster_contains_link_marker(card, marker);
	}

	auto CardStateResolver::effective_monster_contains_any_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return origin_monster_contains_any_link_markers(card, markers);
	}

	auto CardStateResolver::effective_monster_contains_all_link_markers(const state::CardInstance& card, const utility::EnumMask<domain::LinkMarker> markers) const noexcept -> bool
	{
		return origin_monster_contains_all_link_markers(card, markers);
	}

	auto CardStateResolver::effective_subtypes(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::CardSubtype>
	{
		auto result = static_flags<domain::CardSubtype>(card, dsl::Primitive::ADD_CARD_SUBTYPE);
		result.unite_with(origin_subtypes(card));
		result.subtract_with(static_flags<domain::CardSubtype>(card, dsl::Primitive::REMOVE_CARD_SUBTYPE));

		return result;
	}

	auto CardStateResolver::effective_contains_subtype(const state::CardInstance& card, const domain::CardSubtype subtype) const noexcept -> bool
	{
		return effective_subtypes(card).contains(subtype);
	}

	auto CardStateResolver::effective_contains_any_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return !effective_subtypes(card).intersect(subtypes).empty();
	}

	auto CardStateResolver::effective_contains_all_subtypes(const state::CardInstance& card, const utility::EnumMask<domain::CardSubtype> subtypes) const noexcept -> bool
	{
		return effective_subtypes(card).intersect(subtypes) == subtypes;
	}

	auto CardStateResolver::effective_archetypes(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::archetypes_type&
	{
		// TODO
		return origin_archetypes(card);
	}

	auto CardStateResolver::effective_contains_archetype(const state::CardInstance& card, const dsl::ArchetypeId archetype) const noexcept -> bool
	{
		const auto& effected = effective_archetypes(card);

		return std::ranges::contains(effected, archetype);
	}

	auto CardStateResolver::effective_contains_any_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		const auto& effected = effective_archetypes(card);

		return std::ranges::any_of(
			archetypes,
			[&effected](const dsl::ArchetypeId& archetype) noexcept -> bool
			{
				return std::ranges::contains(effected, archetype);
			}
		);
	}

	auto CardStateResolver::effective_contains_all_archetypes(const state::CardInstance& card, const std::span<const dsl::ArchetypeId> archetypes) const noexcept -> bool
	{
		const auto& effected = effective_archetypes(card);

		return std::ranges::all_of(
			archetypes,
			[&effected](const dsl::ArchetypeId& archetype) noexcept -> bool
			{
				return std::ranges::contains(effected, archetype);
			}
		);
	}

	auto CardStateResolver::effective_code_list(const state::CardInstance& card) const noexcept -> const dsl::CardIdentity::code_list_type&
	{
		// TODO
		return origin_code_list(card);
	}

	auto CardStateResolver::effective_contains_code(const state::CardInstance& card, const domain::CardCode code) const noexcept -> bool
	{
		return (card.has_code() && effective_code(card) == code) || std::ranges::contains(effective_code_list(card), code);
	}

	auto CardStateResolver::effective_contains_any_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		const auto primary = card.has_code() ? std::optional{effective_code(card)} : std::nullopt;
		const auto& additional = effective_code_list(card);

		return std::ranges::any_of(
			codes,
			[&](const domain::CardCode code) noexcept
			{
				return primary == code || std::ranges::contains(additional, code);
			}
		);
	}

	auto CardStateResolver::effective_contains_all_codes(const state::CardInstance& card, const std::span<const domain::CardCode> codes) const noexcept -> bool
	{
		const auto primary = card.has_code() ? std::optional{effective_code(card)} : std::nullopt;
		const auto& additional = effective_code_list(card);

		return std::ranges::all_of(
			codes,
			[&](const domain::CardCode code) noexcept
			{
				return primary == code || std::ranges::contains(additional, code);
			}
		);
	}

	auto CardStateResolver::effective_protections(const state::CardInstance& card) const noexcept -> utility::EnumMask<domain::Protection>
	{
		return static_flags<domain::Protection>(card, dsl::Primitive::ADD_PROTECTION);
	}

	auto CardStateResolver::effective_contains_protection(const state::CardInstance& card, const domain::Protection protection) const noexcept -> bool
	{
		return effective_protections(card).contains(protection);
	}

	auto CardStateResolver::effective_contains_any_protections(const state::CardInstance& card, const utility::EnumMask<domain::Protection> protections) const noexcept -> bool
	{
		return !effective_protections(card).intersect(protections).empty();
	}

	auto CardStateResolver::effective_contains_all_protections(const state::CardInstance& card, const utility::EnumMask<domain::Protection> protections) const noexcept -> bool
	{
		return effective_protections(card).intersect(protections) == protections;
	}

	auto CardStateResolver::can_attack_directly(const state::CardInstance& card) const noexcept -> bool
	{
		bool direct = false;
		visit_static_modifiers(
			card,
			{dsl::Primitive::CAN_ATTACK_DIRECTLY},
			[&](dsl::Primitive, const std::vector<Value>&) noexcept -> void
			{
				direct = true;
			}
		);

		return direct;
	}

	auto CardStateResolver::normal_summon_requirements(const domain::Player player, const state::reference_slot_type card) const noexcept -> NormalSummonRequirementList
	{
		// 规则基线:原本等级(5-6一只,7以上两只),祭品来自自己场上
		const auto level = origin_monster_level(card);
		if (!level.has_value())
		{
			return {};
		}

		std::size_t baseline = 0;
		if (*level >= 7)
		{
			baseline = 2;
		}
		else if (*level >= 5)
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
}
