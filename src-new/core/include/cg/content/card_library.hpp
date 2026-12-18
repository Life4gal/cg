#pragma once

#include <condition_variable>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include <cg/content/card_set.hpp>

namespace cg::content
{
	// ================================================================
	// 卡定义库(同一环境内共享)
	// - 对局开始:把本局用到的卡密一次性交给 build(),得到 CardSet
	// - 缺的卡在 build() 内部读盘,调用方等待
	// - 读盘不持全局锁:不同卡密互不阻塞;同一张卡并发构建时只读一次,
	//   其余请求等待并复用同一份定义
	// - 库不持有卡定义:定义由 CardSet 持有,最后一份集合消失即释放
	//   (库里只留弱引用,定义是否存活由 CardSet 决定)
	// - 可注册多个根目录:按注册顺序查找,先命中的文件生效
	//   (例如调试期把补丁目录插到最前面)
	// ================================================================

	class CardLibrary
	{
	public:
		using error_type = std::string;
		using result_type = std::expected<CardSet, std::vector<error_type>>;

	private:
		// 单个卡密的载入状态:每张卡一把锁,读这张卡不阻塞读别的卡
		class Slot
		{
		public:
			std::mutex mutex{};
			std::condition_variable ready{};

			// 载入中:
			// - false: 未载入
			// - true: 取决于definition
			bool loading{false};
			// expired: 未载入完成或者需要重新载入
			// 非空: 载入完成
			// 已载入的定义(弱引用:定义由 CardSet 持有)
			std::weak_ptr<const CardDefinition> definition{};
		};

		using slots_type = std::map<domain::CardCode, std::shared_ptr<Slot>>;

		std::reference_wrapper<const Vocabulary> vocabulary_;

		mutable std::mutex mutex_;
		// 卡密 -> 载入状态
		mutable slots_type slots_;
		// 卡脚本根目录(按注册顺序查找)
		mutable std::mutex roots_mutex_;

		std::vector<std::filesystem::path> roots_;

		// 取(必要时建立)该卡密的状态;只持极短的全局锁
		[[nodiscard]] auto slot_of(domain::CardCode code) const noexcept -> std::shared_ptr<Slot>;

		// 取已载入的定义(未载入/已释放返回空)
		[[nodiscard]] auto definition_of(domain::CardCode code) const noexcept -> std::shared_ptr<const CardDefinition>;

		// 确保该卡已载入:读盘在锁外完成;失败时给出错误
		[[nodiscard]] auto load_one(domain::CardCode code, Slot& slot, error_type& error) const noexcept -> std::shared_ptr<const CardDefinition>;

		// 在已注册的根目录里找一个存在的脚本文件
		[[nodiscard]] auto locate(domain::CardCode code) const noexcept -> std::optional<std::filesystem::path>;

	public:
		explicit CardLibrary(const Vocabulary& vocabulary) noexcept;

		CardLibrary(const CardLibrary&) = delete;
		auto operator=(const CardLibrary&) -> CardLibrary& = delete;
		CardLibrary(CardLibrary&&) = delete;
		auto operator=(CardLibrary&&) -> CardLibrary& = delete;

		~CardLibrary() noexcept = default;

		// 默认已注册根目录"cards"
		// 注册根目录(重复注册会被忽略);后注册的排在后面
		auto add_root(const std::filesystem::path& root) noexcept -> void;
		// 移除根目录
		auto remove_root(const std::filesystem::path& root) noexcept -> void;
		// 获取当前注册的根目录
		// 不要引用,直接拷贝
		[[nodiscard]] auto roots() const noexcept -> std::vector<std::filesystem::path>;

		// 是否载入了任意卡
		[[nodiscard]] auto empty() const noexcept -> bool;
		// 已载入卡数量
		[[nodiscard]] auto size() const noexcept -> std::size_t;
		// 指定卡是否已载入
		[[nodiscard]] auto contains(domain::CardCode code) const noexcept -> bool;
		// 该卡定义被多少份存活集合共享(未载入返回0)
		[[nodiscard]] auto ref_count(domain::CardCode code) const noexcept -> std::size_t;

		// 构建本局所需的卡定义集合
		// - 缺的卡在这里读盘(调用方等待);读盘不持全局锁:不同卡密互不阻塞,
		//   同一张卡并发构建时只读一次,其余等待并复用同一份定义
		// - 任一卡密失败 -> 错误列表(逐个"文件: 原因"),调用方据此拒绝开局
		[[nodiscard]] auto build(std::span<const domain::CardCode> codes) const noexcept -> result_type;
	};
}
