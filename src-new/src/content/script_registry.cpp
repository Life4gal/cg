#include <cg/content/script_registry.hpp>

#include <charconv>
#include <fstream>
#include <sstream>

#include <cg/content/card_reader_json.hpp>

#include <libassert/assert.hpp>

namespace cg::content
{
	namespace
	{
		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}
	}

	auto ScriptRegistry::Staged::add(const domain::CardCode code, dsl::CardScript script, const std::uint64_t body_hash) noexcept -> bool
	{
		const auto [it, inserted] = scripts.insert_or_assign(code, Script{.script = std::move(script), .body_hash = body_hash});

		return inserted;
	}

	ScriptRegistry::ScriptRegistry() noexcept = default;

	ScriptRegistry::~ScriptRegistry() noexcept = default;

	auto ScriptRegistry::take_errors() noexcept -> std::vector<std::string>
	{
		return std::exchange(errors_, {});
	}

	auto ScriptRegistry::take() noexcept -> std::vector<CardDefinition>
	{
		auto [scripts] = std::exchange(staged_, Staged{});

		return
				scripts |
				std::views::as_rvalue |
				std::views::transform(
					[](std::pair<const domain::CardCode, Script>&& item) noexcept -> CardDefinition
					{
						const auto code = item.first;
						const auto hash = item.second.body_hash;

						return {code, std::move(item).second.script, hash};
					}
				) |
				std::ranges::to<std::vector<CardDefinition>>();
	}

	auto ScriptRegistry::load_file(const domain::CardCode code, const std::filesystem::path& file) noexcept -> bool
	{
		LIBASSERT_DEBUG_ASSERT(is_regular_file(file));

		const auto extension = file.extension();

		if (extension == ".json")
		{
			const auto name = file.filename().string();

			std::ifstream stream{file, std::ios::binary};
			if (!stream.good())
			{
				errors_.push_back(std::format("{}: cannot open", name));
				return false;
			}

			std::stringstream buffer{};
			buffer << stream.rdbuf();

			const auto text = buffer.str();

			// 脚本体哈希:指纹要能反映"脚本内容变了"
			auto body_hash = 14695981039346656037ull;
			for (const auto ch: text)
			{
				body_hash = mix(body_hash, static_cast<std::uint64_t>(static_cast<unsigned char>(ch)));
			}

			const auto json = nlohmann::json::parse(text, nullptr, false);
			if (json.is_discarded())
			{
				errors_.push_back(std::format("{}: invalid JSON", name));
				return false;
			}

			auto script = CardReaderJson::instance().read_card_script(code, json, name);
			for (const auto& diagnostic: CardReaderJson::instance().take_diagnostics())
			{
				errors_.push_back(std::format("{}: {}", diagnostic.path, diagnostic.message));
			}

			if (!script.has_value())
			{
				return false;
			}

			if (!staged_.add(code, *std::move(script), body_hash))
			{
				errors_.push_back(std::format("{}: 卡密 {} 重复", name, std::to_underlying(code)));
				return false;
			}

			return true;
		}

		errors_.push_back(std::format("暂不支持 {} 格式的脚本", extension.string()));
		return false;
	}

	auto ScriptRegistry::load(const std::filesystem::path& root, const std::span<const domain::CardCode> card_codes) noexcept -> bool
	{
		errors_.clear();

		auto ok = true;
		for (const auto code: card_codes)
		{
			// JSON
			if (const auto json_file = root / std::format("{}.json", std::to_underlying(code));
				is_regular_file(json_file))
			{
				if (!load_file(code, json_file))
				{
					ok = false;
				}

				continue;
			}

			//
			errors_.push_back(std::format("找不到卡牌 {} 的脚本文件", std::to_underlying(code)));
			ok = false;
		}

		return ok;
	}

	auto ScriptRegistry::load_file(const std::filesystem::path& file) noexcept -> bool
	{
		errors_.clear();

		if (!is_regular_file(file))
		{
			errors_.push_back(std::format("{}: 不是可读的文件", file.filename().string()));
			return false;
		}

		std::underlying_type_t<domain::CardCode> value{};
		const auto stem = file.stem().string();
		if (const auto [ptr, ec] = std::from_chars(stem.data(), stem.data() + stem.size(), value);
			ec != std::errc{} || ptr != stem.data() + stem.size())
		{
			errors_.push_back(std::format("{}: file name is not a card code", file.filename().string()));
			return false;
		}

		return load_file(domain::CardCode{value}, file);
	}
}
