#pragma once

#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include <cg/content/card_library.hpp>

namespace cg::test
{
	// 写一个卡脚本文件(文件名即卡密)
	inline auto write_script(const std::filesystem::path& directory, const std::string_view name, const std::string_view text) -> void
	{
		std::ofstream stream{directory / name, std::ios::binary};
		stream << text;
	}

	// 临时目录:构造时清空,析构时删除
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

	// 临时替换卡库的根目录集合,析构时原样恢复
	// - CardLibrary 是进程级单例,默认根 "cards" 会遮蔽测试目录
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
}
