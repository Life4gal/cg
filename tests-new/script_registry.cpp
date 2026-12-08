#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <memory>
#include <ranges>
#include <span>
#include <thread>
#include <vector>

#include <cg/content/card_library.hpp>
#include <cg/content/script_registry.hpp>

#include <doctest/doctest.h>

namespace
{
	using namespace cg;

	auto write_script(const std::filesystem::path& directory, const std::string_view name, const std::string_view text) -> void
	{
		std::ofstream stream{directory / name, std::ios::binary};
		stream << text;
	}

	class TempDirectory
	{
	private:
		std::filesystem::path path_;

	public:
		explicit TempDirectory(const std::string_view name)
			: path_{std::filesystem::temp_directory_path() / name}
		{
			std::filesystem::remove_all(path_);
			std::filesystem::create_directories(path_);
		}

		TempDirectory(const TempDirectory&) = delete;
		auto operator=(const TempDirectory&) -> TempDirectory& = delete;
		TempDirectory(TempDirectory&&) = delete;
		auto operator=(TempDirectory&&) -> TempDirectory& = delete;

		~TempDirectory()
		{
			std::error_code code{};
			std::filesystem::remove_all(path_, code);
		}

		[[nodiscard]] auto path() const noexcept -> const std::filesystem::path&
		{
			return path_;
		}
	};

	// 目录里的全部卡密(仅测试用:模拟"服务端知道本局用到的卡密")
	[[nodiscard]] auto all_codes(const std::filesystem::path& directory) -> std::vector<domain::CardCode>
	{
		std::vector<domain::CardCode> codes{};

		for (const auto& entry: std::filesystem::directory_iterator{directory})
		{
			if (entry.path().extension() != ".json")
			{
				continue;
			}

			const auto stem = entry.path().stem().string();
			std::underlying_type_t<domain::CardCode> value{};
			if (const auto [ptr, ec] = std::from_chars(stem.data(), stem.data() + stem.size(), value);
				ec != std::errc{} || ptr != stem.data() + stem.size())
			{
				continue;
			}

			codes.push_back(static_cast<domain::CardCode>(value));
		}

		return codes;
	}

	// 临时替换库的根目录集合
	// - CardLibrary 是进程级单例,默认根 "cards" 会遮蔽测试目录,所以整组换掉
	// - 退出时原样恢复
	class RootsGuard
	{
	private:
		std::vector<std::filesystem::path> saved_;

	public:
		explicit RootsGuard(const std::span<const std::filesystem::path> roots)
		{
			auto& library = content::CardLibrary::instance();

			saved_ = library.roots();
			for (const auto& root: saved_)
			{
				library.remove_root(root);
			}

			for (const auto& root: roots)
			{
				library.add_root(root);
			}
		}

		RootsGuard(const RootsGuard&) = delete;
		auto operator=(const RootsGuard&) -> RootsGuard& = delete;
		RootsGuard(RootsGuard&&) = delete;
		auto operator=(RootsGuard&&) -> RootsGuard& = delete;

		~RootsGuard() noexcept
		{
			auto& library = content::CardLibrary::instance();

			for (const auto& root: library.roots())
			{
				library.remove_root(root);
			}

			for (const auto& root: saved_)
			{
				library.add_root(root);
			}
		}
	};

	constexpr auto plain_card = R"({"identity":{"spell":{"tags":["NORMAL"]}},"effects":[{"type":"activated","activation":{"mode":"activation"},"effect":[]}]})";
}

TEST_CASE("content:: 按卡密构建对局视图")
{
	const std::filesystem::path directory{CG_CARDS_NEW_DIR};
	REQUIRE(std::filesystem::is_directory(directory));

	const auto codes = all_codes(directory);
	REQUIRE(codes.size() > 0);

	const RootsGuard guard{std::array{directory}};
	auto& library = content::CardLibrary::instance();

	const auto built = library.build(codes);
	REQUIRE(built.has_value());

	const auto& card_set = *built;
	CHECK(card_set.size() == codes.size());
	// 库只是观察者:集合活着,库就看得到
	CHECK(library.size() == codes.size());

	for (const auto& [code, definition]: card_set.definitions())
	{
		// 一个脚本严格对应一张卡
		CHECK(definition->script.identity.code == code);
		CHECK(card_set.find_script_identity(code) == &definition->script.identity);
	}
}

TEST_CASE("content:: 只构建对局需要的卡")
{
	const std::filesystem::path directory{CG_CARDS_NEW_DIR};
	REQUIRE(std::filesystem::is_directory(directory));

	auto codes = all_codes(directory);
	REQUIRE(codes.size() >= 2);

	const std::vector<domain::CardCode> pool{codes.front(), codes.back()};

	const RootsGuard guard{std::array{directory}};
	auto& library = content::CardLibrary::instance();

	CHECK(library.empty());

	const auto built = library.build(pool);
	REQUIRE(built.has_value());

	const auto& card_set = *built;
	CHECK(card_set.size() == 2);
	CHECK(card_set.find_script(pool.front()) != nullptr);
	CHECK(card_set.find_script_identity(pool.back()) != nullptr);
	// 只载入了这两张
	CHECK(library.size() == 2);
}

TEST_CASE("content:: 已载入的卡不重复读盘")
{
	const TempDirectory directory{"cg-cardset-cache"};
	write_script(directory.path(), "6100.json", plain_card);
	write_script(directory.path(), "6101.json", plain_card);

	const std::vector<domain::CardCode> codes{domain::CardCode{6100}, domain::CardCode{6101}};

	const RootsGuard guard{std::array{directory.path()}};
	auto& library = content::CardLibrary::instance();

	const auto first_build = library.build(codes);
	REQUIRE(first_build.has_value());
	const auto& first = *first_build;

	// 文件全删掉:第二次构建只能靠库里的定义
	for (const auto& entry: std::filesystem::directory_iterator{directory.path()})
	{
		std::filesystem::remove(entry.path());
	}

	const auto second_build = library.build(codes);
	REQUIRE(second_build.has_value());
	const auto& second = *second_build;

	// 同一卡密在同一时刻只有一份定义
	CHECK(second.find_script(domain::CardCode{6100}) == first.find_script(domain::CardCode{6100}));
	CHECK(second.fingerprint() == first.fingerprint());

	// 只要其中一张:同样不需要读盘
	const auto subset_build = library.build(std::vector{domain::CardCode{6100}});
	REQUIRE(subset_build.has_value());
	CHECK(subset_build->size() == 1);
	CHECK(library.size() == 2);
}

TEST_CASE("content:: 多根目录按注册顺序生效")
{
	const TempDirectory first{"cg-root-first"};
	const TempDirectory second{"cg-root-second"};

	const auto card = [](const int count) noexcept -> std::string
	{
		return std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"usage":{{"kind":"TURN_PER_CARD","count":{}}},"effect":[]}}]}})",
			count
		);
	};

	write_script(first.path(), "6300.json", card(1));
	write_script(second.path(), "6300.json", card(2));

	const std::vector<domain::CardCode> codes{domain::CardCode{6300}};
	auto& library = content::CardLibrary::instance();

	const auto fingerprint_of = [&](const std::span<const std::filesystem::path> roots) -> std::uint64_t
	{
		const RootsGuard guard{roots};
		const auto built = library.build(codes);
		REQUIRE(built.has_value());

		return built->fingerprint();
	};

	const auto from_first = fingerprint_of(std::array{first.path()});
	const auto from_second = fingerprint_of(std::array{second.path()});
	REQUIRE(from_first != from_second);

	// 先注册的先命中
	CHECK(fingerprint_of(std::array{first.path(), second.path()}) == from_first);
	CHECK(fingerprint_of(std::array{second.path(), first.path()}) == from_second);

	// 移除根目录后不再找得到
	{
		const RootsGuard guard{std::array{first.path()}};
		content::CardLibrary::instance().remove_root(first.path());
		CHECK_FALSE(library.build(codes).has_value());
	}
}

TEST_CASE("content:: 缺文件与坏脚本都被拒绝")
{
	SUBCASE("缺少脚本文件")
	{
		const TempDirectory directory{"cg-cardset-missing"};
		const RootsGuard guard{std::array{directory.path()}};
		auto& library = content::CardLibrary::instance();

		const auto built = library.build(std::vector{domain::CardCode{4243}});
		REQUIRE_FALSE(built.has_value());
		CHECK(std::ranges::any_of(
			built.error(),
			[](const std::string& error) noexcept -> bool
			{
			return error.find("找不到脚本") != std::string::npos;
			}
		));
		// 失败的构建不留下条目
		CHECK(library.empty());
	}

	SUBCASE("脚本缺少 identity")
	{
		const TempDirectory directory{"cg-cardset-bad"};
		write_script(directory.path(), "4242.json", R"({"effects":[]})");

		const RootsGuard guard{std::array{directory.path()}};
		auto& library = content::CardLibrary::instance();

		const auto built = library.build(std::vector{domain::CardCode{4242}});
		REQUIRE_FALSE(built.has_value());
		CHECK(std::ranges::any_of(
			built.error(),
			[](const std::string& error) noexcept -> bool
			{
			return error.find("missing") != std::string::npos;
			}
		));
	}
}

TEST_CASE("content:: 指纹覆盖脚本体且与加载顺序无关")
{
	const auto card = [](const int count) noexcept -> std::string
	{
		return std::format(
			R"({{"identity":{{"spell":{{"tags":["NORMAL"]}}}},"effects":[{{"type":"activated","activation":{{"mode":"activation"}},"usage":{{"kind":"TURN_PER_CARD","count":{}}},"effect":[]}}]}})",
			count
		);
	};

	const auto fingerprint_of = [&](const std::string_view name, const int count, const std::vector<domain::CardCode> codes) -> std::uint64_t
	{
		const TempDirectory directory{name};
		write_script(directory.path(), "5000.json", card(count));
		write_script(directory.path(), "5001.json", card(count));

		const RootsGuard guard{std::array{directory.path()}};
		const auto built = content::CardLibrary::instance().build(codes);
		REQUIRE(built.has_value());

		return built->fingerprint();
	};

	SUBCASE("正文不同 -> 指纹不同")
	{
		const std::vector<domain::CardCode> codes{domain::CardCode{5000}, domain::CardCode{5001}};

		CHECK(fingerprint_of("cg-fp-count1", 1, codes) != fingerprint_of("cg-fp-count2", 2, codes));
	}

	SUBCASE("加载顺序不同 -> 指纹相同")
	{
		CHECK(
			fingerprint_of("cg-fp-order-a", 1, {domain::CardCode{5000}, domain::CardCode{5001}})
			== fingerprint_of("cg-fp-order-b", 1, {domain::CardCode{5001}, domain::CardCode{5000}})
		);
	}
}

TEST_CASE("content:: 卡定义随最后一份集合存活")
{
	const TempDirectory directory{"cg-cardset-share"};
	write_script(directory.path(), "6000.json", plain_card);

	const std::vector<domain::CardCode> codes{domain::CardCode{6000}};

	const RootsGuard guard{std::array{directory.path()}};
	auto& library = content::CardLibrary::instance();

	const auto first_build = library.build(codes);
	REQUIRE(first_build.has_value());
	CHECK(library.ref_count(domain::CardCode{6000}) == 1);

	{
		const auto second_build = library.build(codes);
		REQUIRE(second_build.has_value());
		CHECK(library.ref_count(domain::CardCode{6000}) == 2);
		CHECK(first_build->find_script(domain::CardCode{6000}) == second_build->find_script(domain::CardCode{6000}));
	}

	// 第二份集合析构 -> 定义仍在
	CHECK(library.ref_count(domain::CardCode{6000}) == 1);
	CHECK(library.contains(domain::CardCode{6000}));
}

TEST_CASE("content:: 最后一份集合消失,卡定义被释放")
{
	const TempDirectory directory{"cg-cardset-release"};
	write_script(directory.path(), "6001.json", plain_card);

	const std::vector<domain::CardCode> codes{domain::CardCode{6001}};

	const RootsGuard guard{std::array{directory.path()}};
	auto& library = content::CardLibrary::instance();

	{
		const auto built = library.build(codes);
		REQUIRE(built.has_value());
		CHECK(library.ref_count(domain::CardCode{6001}) == 1);
	}

	// 没有持有者 -> 定义释放,库中被观测为"未载入"
	CHECK(library.ref_count(domain::CardCode{6001}) == 0);
	CHECK_FALSE(library.contains(domain::CardCode{6001}));
	CHECK(library.empty());

	// 文件还在 -> 重新构建会重新读盘
	const auto rebuilt = library.build(codes);
	REQUIRE(rebuilt.has_value());
	CHECK(library.size() == 1);
}

TEST_CASE("content:: 并发构建同一批卡只读一次盘")
{
	const TempDirectory directory{"cg-cardset-concurrent"};
	write_script(directory.path(), "6200.json", plain_card);
	write_script(directory.path(), "6201.json", plain_card);

	const std::vector<domain::CardCode> codes{domain::CardCode{6200}, domain::CardCode{6201}};

	const RootsGuard guard{std::array{directory.path()}};
	auto& library = content::CardLibrary::instance();

	// 多线程同时构建同一批卡:同一张卡只读一次,其余等待并复用
	constexpr auto worker_count = 8uz;
	// 持有定义本身:集合随时可能析构,只留脚本指针会失效
	std::vector<std::shared_ptr<const content::CardDefinition>> definitions(worker_count);

	{
		std::vector<std::jthread> workers{};
		workers.reserve(worker_count);
		for (auto index = 0uz; index < worker_count; ++index)
		{
			workers.emplace_back(
				[&library, &codes, &definitions, index]() noexcept -> void
				{
					const auto built = library.build(codes);
					if (!built.has_value())
					{
						return;
					}

					const auto& map = built->definitions();
					if (const auto it = map.find(codes.front());
						it != map.end())
					{
						definitions[index] = it->second;
					}
				}
			);
		}
	}

	REQUIRE(std::ranges::none_of(
		definitions,
		[](const std::shared_ptr<const content::CardDefinition>& definition) noexcept -> bool
		{
		return definition == nullptr;
		}
	));

	// 所有对局共享同一份定义
	for (const auto& definition: definitions)
	{
		CHECK(definition == definitions.front());
	}
}
