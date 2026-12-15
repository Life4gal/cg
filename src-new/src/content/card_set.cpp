#include <cg/content/card_set.hpp>

namespace cg::content
{
	CardSet::CardSet(const Vocabulary& vocabulary, definitions_type definitions, const fingerprint_type fingerprint, StateRegistry states) noexcept
		: vocabulary_{vocabulary},
		  definitions_{std::move(definitions)},
		  fingerprint_{fingerprint},
		  states_{std::move(states)} {}

	CardSet::CardSet(const Vocabulary& vocabulary) noexcept
		: CardSet{vocabulary, {}, 0, {}} {}

	auto CardSet::vocabulary() const noexcept -> const Vocabulary&
	{
		return vocabulary_.get();
	}

	auto CardSet::states() const noexcept -> const StateRegistry&
	{
		return states_;
	}

	auto CardSet::empty() const noexcept -> bool
	{
		return definitions_.empty();
	}

	auto CardSet::size() const noexcept -> size_type
	{
		return definitions_.size();
	}

	auto CardSet::definitions() const noexcept -> const definitions_type&
	{
		return definitions_;
	}

	auto CardSet::has_script(const domain::CardCode code) const noexcept -> bool
	{
		return definitions_.contains(code);
	}

	auto CardSet::find_script(const domain::CardCode code) const noexcept -> const dsl::CardScript*
	{
		if (const auto it = definitions_.find(code);
			it != definitions_.end())
		{
			return &it->second->script;
		}

		return nullptr;
	}

	auto CardSet::find_script_identity(const domain::CardCode code) const noexcept -> const dsl::CardIdentity*
	{
		const auto* script = find_script(code);

		return script != nullptr ? &script->identity : nullptr;
	}

	auto CardSet::has_effect(const dsl::EffectRef ref) const noexcept -> bool
	{
		return find_effect(ref) != nullptr;
	}

	auto CardSet::find_effect(const dsl::EffectRef ref) const noexcept -> const dsl::Effect*
	{
		// 单卡效果数很少,直接在卡内查找;不另建指向脚本内部元素的索引
		const auto* script = find_script(ref.code);
		if (script == nullptr)
		{
			return nullptr;
		}

		for (const auto& effect: script->effects)
		{
			if (effect.index == ref.index)
			{
				return &effect;
			}
		}

		return nullptr;
	}

	auto CardSet::fingerprint() const noexcept -> fingerprint_type
	{
		return fingerprint_;
	}
}
