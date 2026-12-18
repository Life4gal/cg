#pragma once

#include <array>
#include <vector>

namespace cg::utility
{
	template<typename T, std::size_t InlineCapacity = 8>
	class InlineVector
	{
	public:
		constexpr static std::size_t inline_capacity = InlineCapacity;

		using value_type = T;

	private:
		using inline_type = std::array<value_type, inline_capacity>;
		using overflow_type = std::vector<value_type>;

		inline_type inline_;
		overflow_type overflow_;
		std::size_t size_;

	public:
		constexpr InlineVector() noexcept
			: inline_{},
			  overflow_{},
			  size_{0} {}

		[[nodiscard]] constexpr auto empty() const noexcept -> bool
		{
			return size_ == 0;
		}

		[[nodiscard]] constexpr auto size() const noexcept -> std::size_t
		{
			return size_;
		}

		constexpr auto reserve(const std::size_t capacity) noexcept -> void
		{
			if (capacity > inline_capacity)
			{
				overflow_.reserve(capacity - inline_capacity);
			}
		}

		constexpr auto push_back(value_type value) noexcept -> value_type&
		{
			if (size_ < inline_capacity)
			{
				auto& slot = inline_[size_];
				slot = std::move(value);
				size_ += 1;

				return slot;
			}

			if (overflow_.empty())
			{
				overflow_.reserve(inline_capacity);
			}
			overflow_.emplace_back(std::move(value));
			size_ += 1;

			return overflow_.back();
		}

		template<typename Self>
		[[nodiscard]] constexpr auto operator[](this Self&& self, const std::size_t index) noexcept -> decltype(auto)
		{
			if (index < inline_capacity)
			{
				return std::forward<Self>(self).inline_[index];
			}

			return std::forward<Self>(self).overflow_[index - inline_capacity];
		}
	};
}
