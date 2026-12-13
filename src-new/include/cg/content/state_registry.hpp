#pragma once

#include <string>
#include <unordered_map>

#include <cg/utility/hash.hpp>

#include <cg/dsl/state.hpp>

namespace cg::content
{
	// 状态键注册表(开放名域)
	// - 脚本在"state"块里声明名字与寿命,加载期intern成StateKey
	// - 同名重复声明且寿命一致 = 幂等(多个脚本可以共用同一个键);寿命冲突 = 加载期错误
	class StateRegistry
	{
	public:
		class State
		{
		public:
			std::string_view name;
			dsl::StateDeclaration declaration;
		};

		using indices_type = std::unordered_map<std::string, dsl::StateKey, utility::hash<std::string>, std::equal_to<>>;
		using states_type = std::vector<State>;

		// 最多Key数量
		// constexpr static auto max_count = dsl::StateKey::invalid;
		constexpr static auto max_count = std::numeric_limits<dsl::StateKey::value_type>::max();

	private:
		indices_type indices_;
		states_type states_;

		StateRegistry() noexcept = default;

		// 仅内部移动
		StateRegistry(StateRegistry&&) noexcept = default;
		auto operator=(StateRegistry&&) noexcept -> StateRegistry& = default;

	public:
		// 不可复制
		StateRegistry(const StateRegistry&) noexcept = delete;
		auto operator=(const StateRegistry&) noexcept -> StateRegistry& = delete;

		~StateRegistry() noexcept = default;

		[[nodiscard]] static auto instance() noexcept -> StateRegistry&;

		// 声明(存在则校验寿命一致)
		// 返回:键;寿命冲突返回null-opt
		[[nodiscard]] auto declare(std::string name, dsl::StateDeclaration declaration) noexcept -> std::optional<dsl::StateKey>;

		// 按名字取键;没有声明过时返回无效键
		[[nodiscard]] auto find(std::string_view name) const noexcept -> dsl::StateKey;

		// 获取键对应的名字
		[[nodiscard]] auto name_of(dsl::StateKey key) const noexcept -> std::string_view;

		// 获取键对应的生命周期
		[[nodiscard]] auto declaration_of(dsl::StateKey key) const noexcept -> const dsl::StateDeclaration*;
	};
}
