#pragma once

#include <algorithm>
#include <initializer_list>
#include <string_view>

#include <nlohmann/json.hpp>

namespace cg::content::json
{
	// 检查json中的key都在keys列表中
	[[nodiscard]] constexpr auto only_specified_keys(const nlohmann::json& json, const std::initializer_list<std::string_view> keys) noexcept -> bool
	{
		for (const auto& [key, _]: json.items())
		{
			if (!std::ranges::contains(keys, key))
			{
				return false;
			}
		}

		return true;
	}
}
