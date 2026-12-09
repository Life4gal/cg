#pragma once

#include <cg/dsl/vocabulary.hpp>

namespace cg::content
{
	// 词汇表 = 有序条目集合;构建期校验 name/id 唯一性与签名一致性。
	class Vocabulary
	{
	public:
		using size_type = dsl::PrimitiveDefinitions::size_type;

	private:
		dsl::PrimitiveDefinitions definitions_;

		[[nodiscard]] auto generate_id() const noexcept -> dsl::PrimitiveId;

		// 注册原语并显式指定是否改变状态(与 kind 推导不符时使用)
		auto do_register(
			std::string name,
			dsl::PrimitiveKind kind,
			bool mutating,
			utility::EnumMask<dsl::Phase> phases,
			std::vector<dsl::ParamDefinition> params,
			dsl::TypeId returns,
			std::string doc
		) noexcept -> void;

		// 注册原语:是否改变状态默认由 kind 推导(ACTION = 会改状态)
		auto do_register(
			std::string name,
			dsl::PrimitiveKind kind,
			utility::EnumMask<dsl::Phase> phases,
			std::vector<dsl::ParamDefinition> params,
			dsl::TypeId returns,
			std::string doc
		) noexcept -> void;

		auto do_register_all() noexcept -> void;

		Vocabulary() noexcept = default;

		// 仅内部移动
		Vocabulary(Vocabulary&&) noexcept = default;
		auto operator=(Vocabulary&&) noexcept -> Vocabulary& = default;

	public:
		// 不可复制
		Vocabulary(const Vocabulary&) noexcept = delete;
		auto operator=(const Vocabulary&) noexcept -> Vocabulary& = delete;

		~Vocabulary() noexcept = default;

		// ----------------------------------------------------------------
		// 单例(构建期注册一次,之后只读)
		// ----------------------------------------------------------------

		[[nodiscard]] static auto instance() noexcept -> const Vocabulary&;

		// ----------------------------------------------------------------
		// 查询
		// ----------------------------------------------------------------

		// 全部原语定义(下标即dsl::PrimitiveId::raw())
		[[nodiscard]] auto definitions() const noexcept -> const dsl::PrimitiveDefinitions&;

		// 基于原语ID查询对应原语定义
		[[nodiscard]] auto find(dsl::PrimitiveId id) const noexcept -> const dsl::PrimitiveDefinition*;
		// 基于原语名查询对应原语定义
		[[nodiscard]] auto find(std::string_view name) const noexcept -> const dsl::PrimitiveDefinition*;

		// 是否未注册任何原语
		[[nodiscard]] auto empty() const noexcept -> bool;
		// 注册的原语数量
		[[nodiscard]] auto size() const noexcept -> size_type;

		// ----------------------------------------------------------------
		// 自检(仅供测试/启动期校验)
		// ----------------------------------------------------------------

		// 词表校验:name/id 唯一、类型已注册、参数形态合法
		// 返回错误列表(空 = 通过)
		[[nodiscard]] auto validate() const noexcept -> std::vector<std::string>;
	};
}
