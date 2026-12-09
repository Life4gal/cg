#include <cg/flow/handle.hpp>

#include <libassert/assert.hpp>

namespace cg::flow
{
	auto HandleTable::RefHash::operator()(const state::reference_slot_type card) noexcept -> std::size_t
	{
		// 实例地址
		return reinterpret_cast<std::size_t>(&card.get());
	}

	auto HandleTable::generate_handle() noexcept -> Handle
	{
		const auto handle = next_handle_;
		next_handle_ += 1;
		return Handle{handle};
	}

	HandleTable::HandleTable() noexcept
		: next_handle_{0} {}

	auto HandleTable::assign(const state::reference_slot_type card) noexcept -> Handle
	{
		const auto handle = generate_handle();
		const auto index = entries_.size();

		entries_.emplace_back(handle, card);
		indices_.emplace(handle, index);
		reverse_.emplace(card, handle);

		return handle;
	}

	auto HandleTable::rebind(const Handle handle, const state::reference_slot_type card) noexcept -> void
	{
		if (const auto it = indices_.find(handle);
			it != indices_.end())
		{
			auto& [old_handle, old_card] = entries_[it->second];

			reverse_.erase(old_card);
			reverse_.emplace(card, handle);
			old_card = card;

			return;
		}

		const auto index = entries_.size();

		entries_.emplace_back(handle, card);
		indices_.emplace(handle, index);
		reverse_.emplace(card, handle);

		if (handle.raw() >= next_handle_)
		{
			next_handle_ = handle.raw() + 1;
		}
	}

	auto HandleTable::clear() noexcept -> void
	{
		entries_.clear();
		indices_.clear();
		reverse_.clear();
		next_handle_ = 0;
	}

	auto HandleTable::resolve(const Handle handle) const noexcept -> std::optional<state::reference_slot_type>
	{
		const auto index_it = indices_.find(handle);
		if (index_it == indices_.end())
		{
			return std::nullopt;
		}

		const auto index = index_it->second;
		LIBASSERT_DEBUG_ASSERT(index < entries_.size());
		const auto& entry = entries_[index];
		LIBASSERT_DEBUG_ASSERT(entry.first == handle);

		return entry.second;
	}

	auto HandleTable::handle_of(const state::reference_slot_type card) const noexcept -> std::optional<Handle>
	{
		const auto it = reverse_.find(card);
		if (it == reverse_.end())
		{
			return std::nullopt;
		}

		return it->second;
	}

	auto HandleTable::entries() const noexcept -> const entries_type&
	{
		return entries_;
	}

	auto HandleTable::empty() const noexcept -> bool
	{
		return entries_.empty();
	}

	auto HandleTable::size() const noexcept -> size_type
	{
		return entries_.size();
	}
}
