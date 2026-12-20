#include <cg/content/card_library.hpp>

#include <algorithm>
#include <ranges>
#include <format>

#include <cg/content/script_registry.hpp>

namespace cg::content
{
	namespace
	{
		constexpr auto fingerprint_seed = 14695981039346656037ull;

		// 默认根目录(相对工作目录)
		constexpr auto default_root = "cards";

		// FNV-1a
		[[nodiscard]] constexpr auto mix(std::uint64_t hash, const std::uint64_t value) noexcept -> std::uint64_t
		{
			hash ^= value;
			hash *= 1099511628211ull;

			return hash;
		}

		// 去重并排序:指纹与调用顺序无关
		[[nodiscard]] auto normalize(const std::span<const domain::CardCode> codes) -> std::vector<domain::CardCode>
		{
			std::vector<domain::CardCode> result{codes.begin(), codes.end()};
			std::ranges::sort(result);
			result.erase(std::ranges::unique(result).begin(), result.end());

			return result;
		}
	}

	auto CardLibrary::slot_of(const domain::CardCode code) const noexcept -> std::shared_ptr<Slot>
	{
		const std::scoped_lock lock{mutex_};

		auto& slot = slots_[code];
		if (slot == nullptr)
		{
			slot = std::make_shared<Slot>();
		}

		return slot;
	}

	auto CardLibrary::definition_of(const domain::CardCode code) const noexcept -> std::shared_ptr<const CardDefinition>
	{
		std::shared_ptr<Slot> slot{};
		{
			const std::scoped_lock lock{mutex_};

			const auto it = slots_.find(code);
			if (it == slots_.end())
			{
				return nullptr;
			}

			slot = it->second;
		}

		const std::scoped_lock lock{slot->mutex};
		return slot->definition.lock();
	}

	auto CardLibrary::load_one(const domain::CardCode code, Slot& slot, error_type& error) const noexcept -> std::shared_ptr<const CardDefinition>
	{
		std::unique_lock lock{slot.mutex};

		for (;;)
		{
			// 已被载入(别人读的或自己读的)且仍存活
			if (const auto definition = slot.definition.lock();
				definition != nullptr)
			{
				return definition;
			}

			if (!slot.loading)
			{
				break;
			}

			// 同一张卡正在被读:等它读完再复用,不重复读
			slot.ready.wait(lock);
		}

		// 声明"我在读":后来的请求会在 condition_variable 上等待
		slot.loading = true;

		lock.unlock();

		// 读盘:不持任何锁,避免阻塞其它卡密/其它对局
		std::shared_ptr<const CardDefinition> definition{};
		{
			ScriptRegistry registry{vocabulary_};

			const auto file = locate(code);
			if (!file.has_value())
			{
				error = std::format("{}: 在所有根目录中找不到脚本", std::to_underlying(code));
			}
			else if (!registry.load_file(*file))
			{
				auto errors = registry.take_errors();
				error = errors.empty()
					        ? std::format("{}: 载入失败", file->filename().string())
					        : std::move(errors.front());
			}
			else
			{
				if (auto loaded = registry.take();
					!loaded.empty())
				{
					definition = std::make_shared<const CardDefinition>(std::move(loaded.front()));
				}
				else
				{
					error = std::format("{}: 载入失败", file->filename().string());
				}
			}
		}

		lock.lock();

		slot.loading = false;
		if (definition != nullptr)
		{
			slot.definition = definition;
		}

		slot.ready.notify_all();

		return definition;
	}

	auto CardLibrary::locate(const domain::CardCode code) const noexcept -> std::optional<std::filesystem::path>
	{
		const std::scoped_lock lock{roots_mutex_};

		for (const auto& root: roots_)
		{
			// JSON
			if (auto json_file = root / std::format("{}.json", std::to_underlying(code));
				is_regular_file(json_file))
			{
				return json_file;
			}

			//
		}

		return std::nullopt;
	}

	CardLibrary::CardLibrary(const Vocabulary& vocabulary) noexcept
		: vocabulary_{vocabulary}
	{
		roots_.emplace_back(default_root);
	}

	auto CardLibrary::add_root(const std::filesystem::path& root) noexcept -> void
	{
		const std::scoped_lock lock{roots_mutex_};

		auto normalized = root.lexically_normal();
		if (std::ranges::find(roots_, normalized) != roots_.end())
		{
			return;
		}

		roots_.push_back(std::move(normalized));
	}

	auto CardLibrary::remove_root(const std::filesystem::path& root) noexcept -> void
	{
		const std::scoped_lock lock{roots_mutex_};

		const auto normalized = root.lexically_normal();
		const auto r = std::ranges::remove(roots_, normalized);
		roots_.erase(r.begin(), roots_.end());
	}

	auto CardLibrary::roots() const noexcept -> std::vector<std::filesystem::path>
	{
		const std::scoped_lock lock{roots_mutex_};

		return roots_;
	}

	auto CardLibrary::empty() const noexcept -> bool
	{
		return size() == 0;
	}

	auto CardLibrary::size() const noexcept -> std::size_t
	{
		auto slots = [&]
		{
			const std::scoped_lock lock{mutex_};

			return
					slots_ |
					std::views::values |
					std::ranges::to<std::vector<std::shared_ptr<Slot>>>();
		}();

		return static_cast<std::size_t>(std::ranges::count_if(
			slots,
			[](const std::shared_ptr<Slot>& slot) noexcept -> bool
			{
				const std::scoped_lock lock{slot->mutex};

				return !slot->definition.expired();
			}
		));
	}

	auto CardLibrary::contains(const domain::CardCode code) const noexcept -> bool
	{
		return definition_of(code) != nullptr;
	}

	auto CardLibrary::ref_count(const domain::CardCode code) const noexcept -> std::size_t
	{
		const auto definition = definition_of(code);
		if (definition == nullptr)
		{
			return 0;
		}

		// 本次取到的这一份不算使用者
		return static_cast<std::size_t>(definition.use_count()) - 1;
	}

	auto CardLibrary::build(const std::span<const domain::CardCode> codes) const noexcept -> result_type
	{
		const auto normalized = normalize(codes);

		// 先取状态
		const auto targets = [&]
		{
			return
					normalized |
					std::views::transform(
						[&](const domain::CardCode code) noexcept -> std::pair<domain::CardCode, std::shared_ptr<Slot>>
						{
							return std::make_pair(code, slot_of(code));
						}
					) |
					std::ranges::to<std::vector<std::pair<domain::CardCode, std::shared_ptr<Slot>>>>();
		}();

		CardSet::definitions_type definitions{};
		StateRegistry states{};
		std::vector<error_type> errors{};
		auto fingerprint = fingerprint_seed;

		definitions.reserve(normalized.size());
		for (const auto& [code, slot]: targets)
		{
			error_type error{};
			const auto definition = load_one(code, *slot, error);
			if (definition == nullptr)
			{
				errors.push_back(std::move(error));
				continue;
			}

			fingerprint = mix(fingerprint, static_cast<std::uint64_t>(code));
			fingerprint = mix(fingerprint, definition->body_hash);

			for (const auto& declaration: definition->script.states)
			{
				if (!states.declare(declaration))
				{
					errors.emplace_back(std::format("{}: conflicting state '{}'", std::to_underlying(code), declaration.name));
				}
			}
			definitions.emplace(code, definition);
		}

		if (!errors.empty())
		{
			return std::unexpected{std::move(errors)};
		}

		return CardSet{vocabulary_, std::move(definitions), fingerprint, std::move(states)};
	}
}
