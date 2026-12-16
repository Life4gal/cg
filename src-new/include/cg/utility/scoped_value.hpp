#pragma once

#include <functional>

namespace cg::utility
{
	template<typename T>
	class ScopedValue
	{
	public:
		using value_type = T;

	private:
		std::reference_wrapper<value_type> slot_;
		value_type saved_;

	public:
		ScopedValue(value_type& slot, std::type_identity_t<value_type> value) noexcept
			: slot_{slot},
			  saved_{std::exchange(slot, std::move(value))} {}

		ScopedValue(const ScopedValue&) noexcept = delete;
		auto operator=(const ScopedValue&) noexcept -> ScopedValue& = delete;
		ScopedValue(ScopedValue&&) noexcept = delete;
		auto operator=(ScopedValue&&) noexcept -> ScopedValue& = delete;

		~ScopedValue() noexcept
		{
			slot_.get() = std::move(saved_);
		}
	};
}
