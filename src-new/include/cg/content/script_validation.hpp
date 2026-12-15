#pragma once

#include <optional>
#include <string>
#include <vector>

#include <cg/dsl/card_script.hpp>

namespace cg::content
{
	class Vocabulary;

	class Diagnostic
	{
	public:
		// 定位路径,如 $.effects[0].cost[1]
		std::string path;
		std::string message;

		[[nodiscard]] auto operator==(const Diagnostic&) const -> bool = default;
	};

	class Diagnostics : public std::vector<Diagnostic>
	{
	public:
		using vector::vector;
	};

	// 各前端完成语法解析后共用,成功时补齐怪兽印刷标签,失败时返回首个错误的位置
	[[nodiscard]] auto validate_script(const Vocabulary& vocabulary, dsl::CardScript& script, std::string_view path) noexcept -> std::optional<Diagnostic>;
}
