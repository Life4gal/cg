#pragma once

#include <limits>
#include <string>
#include <vector>

#include <cg/utility/hash.hpp>
#include <cg/utility/opacity.hpp>

namespace cg::dsl
{
	// 状态名在加载时转换为数字,不依赖线程或注册顺序,合并声明时还要核对原名
	class StateKey : public utility::Opacity<class TagStateKey, std::uint64_t, std::numeric_limits<std::uint64_t>::max()>
	{
	public:
		using Opacity::Opacity;

		[[nodiscard]] constexpr static auto of(const std::string_view name) noexcept -> StateKey
		{
			return StateKey{utility::fnv1a_64(name)};
		}
	};

	// 寿命:引擎在各个边界上清点,脚本在声明处选定
	// - 除 PERMANENT/MANUAL 外,"离开场上/翻成里侧"一律失效
	enum class StateLifetime : std::uint8_t
	{
		// 离开场上或翻成里侧即失效
		FACE_UP_ONLY,
		// 本回合结束时失效
		UNTIL_END_OF_TURN,
		// 本次连锁结束时失效
		UNTIL_CHAIN_END,
		// 整局有效
		PERMANENT,
		// 只由脚本手动清除
		MANUAL,
	};

	// 状态挂在谁身上
	enum class StateScope : std::uint8_t
	{
		// 一张卡(默认如此)
		CARD,
		// 一名玩家
		PLAYER,
	};

	class StateDeclaration
	{
	public:
		std::string name;
		StateLifetime lifetime;
		StateScope scope;

		[[nodiscard]] constexpr auto key() const noexcept -> StateKey
		{
			return StateKey::of(name);
		}

		[[nodiscard]] constexpr auto operator==(const StateDeclaration&) const noexcept -> bool = default;
	};

	class StateDeclarationList : public std::vector<StateDeclaration>
	{
	public:
		using vector::vector;
	};
}
