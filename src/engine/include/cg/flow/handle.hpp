#pragma once

#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include <cg/state/slot.hpp>

#include <cg/utility/opacity.hpp>

namespace cg::flow
{
	// 卡牌实例句柄
	class Handle : public utility::Opacity<class TagHandle, std::uint32_t, std::numeric_limits<std::uint32_t>::max()>
	{
	public:
		using Opacity::Opacity;
	};

	using handles_type = std::vector<Handle>;

	// Handle ↔ 实例引用
	// - 引擎内部一律用state::reference_slot_type;只有协议/投影/快照在边界转换
	// - 实例只增不删(State的deque),所以 handle 一经分配不再变化
	class HandleTable
	{
	public:
		using entry_type = std::pair<Handle, state::reference_slot_type>;
		using entries_type = std::vector<entry_type>;

		using size_type = entries_type::size_type;

	private:
		class RefHash
		{
		public:
			[[nodiscard]] static auto operator()(state::reference_slot_type card) noexcept -> std::size_t;
		};

		using indices_type = std::map<Handle, size_type>;
		using reverse_type = std::unordered_map<state::reference_slot_type, Handle, RefHash, std::equal_to<>>;

		entries_type entries_;
		// handle -> entries_ 下标(实现细节;对外不暴露下标)
		indices_type indices_;
		// 实例地址 -> handle(反向查询)
		reverse_type reverse_;

		// 下一个待分配的 handle 数值
		Handle::value_type next_handle_;

		[[nodiscard]] auto generate_handle() noexcept -> Handle;

	public:
		HandleTable() noexcept;

		HandleTable(const HandleTable&) noexcept = delete;
		auto operator=(const HandleTable&) noexcept -> HandleTable& = delete;
		HandleTable(HandleTable&&) noexcept = default;
		auto operator=(HandleTable&&) noexcept -> HandleTable& = delete;

		~HandleTable() noexcept = default;

		// ======================================
		// ---- 登记 ----
		// ======================================

		// 实例创建时登记,分配新handle
		auto assign(state::reference_slot_type card) noexcept -> Handle;

		// 恢复用:按快照给出的handle重填(不改变其它条目)
		auto rebind(Handle handle, state::reference_slot_type card) noexcept -> void;

		// 清空(恢复前使用)
		auto clear() noexcept -> void;

		// ======================================
		// ---- 边界转换 ----
		// ======================================

		// 句柄 -> 实例;无效句柄返回空(拒绝理由由调用方给)
		[[nodiscard]] auto resolve(Handle handle) const noexcept -> std::optional<state::reference_slot_type>;

		// 实例 -> 句柄;未登记返回空
		[[nodiscard]] auto handle_of(state::reference_slot_type card) const noexcept -> std::optional<Handle>;

		// ======================================
		// ---- 查询 ----
		// ======================================

		[[nodiscard]] auto entries() const noexcept -> const entries_type&;
		[[nodiscard]] auto empty() const noexcept -> bool;
		[[nodiscard]] auto size() const noexcept -> size_type;
	};
}
