#pragma once

#include <memory>
#include <unordered_map>

#include <cg/dsl/card_script.hpp>
#include <cg/dsl/effect_ref.hpp>

#include <cg/content/state_registry.hpp>
#include <cg/content/vocabulary.hpp>

namespace cg::content
{
	class CardLibrary;

	// ================================================================
	// 单卡定义:一张卡的全部静态信息(卡密 + 脚本)
	// - 不可变;由 CardSet 持有,多个对局共享同一份
	// ================================================================

	class CardDefinition
	{
	public:
		// 卡密(文件名即卡密)
		domain::CardCode code;
		// 脚本(身份 + 行为)
		dsl::CardScript script;
		// 脚本文件正文哈希
		std::uint64_t body_hash;

		CardDefinition(const domain::CardCode code, dsl::CardScript script, const std::uint64_t body_hash) noexcept
			: code{code},
			  script{std::move(script)},
			  body_hash{body_hash} {}

		CardDefinition(const CardDefinition&) noexcept = delete;
		auto operator=(const CardDefinition&) noexcept -> CardDefinition& = delete;
		CardDefinition(CardDefinition&&) noexcept = default;
		auto operator=(CardDefinition&&) noexcept -> CardDefinition& = default;

		~CardDefinition() noexcept = default;
	};

	// ================================================================
	// 卡定义集合(值类型)
	// - 一场对局可用的卡:卡密 -> 卡定义(定义共享,不拷贝脚本)
	// - 由 CardLibrary 按对局组装;集合本身按值传递/持有
	// - fingerprint:握手/回放/热重载比对
	// ================================================================

	class CardSet
	{
		friend CardLibrary;

	public:
		using definitions_type = std::unordered_map<domain::CardCode, std::shared_ptr<const CardDefinition>>;
		using size_type = definitions_type::size_type;
		using fingerprint_type = std::uint64_t;

	private:
		std::reference_wrapper<const Vocabulary> vocabulary_;

		definitions_type definitions_;
		fingerprint_type fingerprint_;
		StateRegistry states_;

		CardSet(const Vocabulary& vocabulary, definitions_type definitions, fingerprint_type fingerprint, StateRegistry states) noexcept;

	public:
		// 单独执行脚本时只需要词汇表
		explicit CardSet(const Vocabulary& vocabulary) noexcept;

		[[nodiscard]] auto vocabulary() const noexcept -> const Vocabulary&;
		[[nodiscard]] auto states() const noexcept -> const StateRegistry&;

		[[nodiscard]] auto empty() const noexcept -> bool;
		[[nodiscard]] auto size() const noexcept -> size_type;
		[[nodiscard]] auto definitions() const noexcept -> const definitions_type&;

		[[nodiscard]] auto has_script(domain::CardCode code) const noexcept -> bool;
		[[nodiscard]] auto find_script(domain::CardCode code) const noexcept -> const dsl::CardScript*;
		[[nodiscard]] auto find_script_identity(domain::CardCode code) const noexcept -> const dsl::CardIdentity*;

		[[nodiscard]] auto has_effect(dsl::EffectRef ref) const noexcept -> bool;
		[[nodiscard]] auto find_effect(dsl::EffectRef ref) const noexcept -> const dsl::Effect*;

		[[nodiscard]] auto fingerprint() const noexcept -> fingerprint_type;
	};
}
