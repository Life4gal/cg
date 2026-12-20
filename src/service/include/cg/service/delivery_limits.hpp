#pragma once

#include <cstddef>

namespace cg::service
{
	class DeliveryLimits
	{
	public:
		using size_type = std::size_t;

		// 每席未确认更新数量
		constexpr static size_type max_pending_message_count = 64;
		// 每席保留数据估算水位
		constexpr static size_type max_pending_data_size = 4uz * 1024 * 1024;

		size_type messages{max_pending_message_count};
		// 按自有容器容量估算,达到水位后暂停下一次推进
		size_type bytes{max_pending_data_size};
	};
}
