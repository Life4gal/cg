#pragma once

#include <filesystem>
#include <span>
#include <unordered_map>
#include <vector>

#include <cg/content/card_set.hpp>

namespace cg::content
{
	// 卡密 -> 卡脚本
	class ScriptRegistry
	{
	public:
		class Script
		{
		public:
			// 脚本(身份 + 行为)
			dsl::CardScript script;
			// 脚本文件正文哈希
			std::uint64_t body_hash;
		};

		using scripts_type = std::unordered_map<domain::CardCode, Script>;

	private:
		class Staged
		{
		public:
			scripts_type scripts;

			auto add(domain::CardCode code, dsl::CardScript script, std::uint64_t body_hash) noexcept -> bool;
		};

		std::reference_wrapper<const Vocabulary> vocabulary_;

		Staged staged_;
		std::vector<std::string> errors_;

		auto load_file(domain::CardCode code, const std::filesystem::path& file) noexcept -> bool;

	public:
		explicit ScriptRegistry(const Vocabulary& vocabulary) noexcept;

		ScriptRegistry(const ScriptRegistry&) noexcept = delete;
		auto operator=(const ScriptRegistry&) noexcept -> ScriptRegistry& = delete;
		ScriptRegistry(ScriptRegistry&&) noexcept = delete;
		auto operator=(ScriptRegistry&&) noexcept -> ScriptRegistry& = delete;

		~ScriptRegistry() noexcept;

		[[nodiscard]] auto take_errors() noexcept -> std::vector<std::string>;

		[[nodiscard]] auto take() noexcept -> std::vector<CardDefinition>;

		// 按卡密加载(文件名即卡密)
		auto load(const std::filesystem::path& root, std::span<const domain::CardCode> card_codes) noexcept -> bool;

		// 按文件加载(卡密取自文件名)
		auto load_file(const std::filesystem::path& file) noexcept -> bool;
	};
}
