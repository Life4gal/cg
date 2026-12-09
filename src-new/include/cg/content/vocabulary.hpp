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

		[[nodiscard]] static auto instance() noexcept -> const Vocabulary&;

		// 词表校验:name/id 唯一、类型已注册
		// 返回错误列表(空 = 通过)。
		[[nodiscard]] auto validate() const noexcept -> std::vector<std::string>;

		// 全部原语定义(下标即dsl::PrimitiveId::raw())
		[[nodiscard]] auto definitions() const noexcept -> const dsl::PrimitiveDefinitions&;

		[[nodiscard]] auto find(dsl::PrimitiveId id) const noexcept -> const dsl::PrimitiveDefinition*;
		[[nodiscard]] auto find(std::string_view name) const noexcept -> const dsl::PrimitiveDefinition*;

		[[nodiscard]] auto empty() const noexcept -> bool;
		[[nodiscard]] auto size() const noexcept -> size_type;
	};
}
