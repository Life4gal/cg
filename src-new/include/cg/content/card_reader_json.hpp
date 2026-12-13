#pragma once

#include <cg/utility/hash.hpp>

#include <cg/dsl/card_script.hpp>

#include <cg/content/vocabulary.hpp>

#include <nlohmann/json.hpp>

namespace cg::content
{
	class Diagnostic
	{
	public:
		// 定位路径,如 $.effects[0].cost[1]
		std::string path;
		std::string message;

		[[nodiscard]] auto operator==(const Diagnostic&) const -> bool = default;
	};

	class Diagnostics : public std::vector<Diagnostic>
	{
	public:
		using vector::vector;
	};

	class CardReaderJson
	{
	public:
		//

	private:
		using scope_type = std::unordered_map<std::string, dsl::BindingId, utility::hash<std::string>, std::equal_to<>>;

		Diagnostics diagnostics_;

		std::vector<scope_type> scopes_;
		dsl::BindingId::value_type binding_id_;

		auto fail(std::string path, std::string message) noexcept -> void;
		auto fail(std::string_view path, std::string message) noexcept -> void;

		// =====================================================================================
		// dsl::BindingId
		// =====================================================================================

		[[nodiscard]] auto contains_binding(std::string_view name) const noexcept -> bool;
		[[nodiscard]] auto find_binding(std::string_view name) const noexcept -> std::optional<dsl::BindingId>;
		[[nodiscard]] auto generate_binding_id() noexcept -> dsl::BindingId;

		// =====================================================================================
		// dsl::Statement
		// =====================================================================================

		[[nodiscard]] auto read_statement_list(const nlohmann::json& json, dsl::Phase phase, std::string_view path) noexcept -> std::optional<dsl::StatementList>;
		[[nodiscard]] auto read_statement(const nlohmann::json& json, dsl::Phase phase, std::string_view path) noexcept -> std::optional<dsl::Statement>;

		[[nodiscard]] auto read_statement_conjunction(const nlohmann::json::const_iterator& conjunction, std::string_view path) noexcept -> std::optional<dsl::Conjunction>;
		[[nodiscard]] auto read_call_statement_body(const nlohmann::json& json, dsl::Phase phase, std::string_view path) noexcept -> std::optional<dsl::ActionCall>;
		[[nodiscard]] auto read_guard_statement_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::Guard>;
		[[nodiscard]] auto read_if_statement_body(const nlohmann::json& json, dsl::Phase phase, std::string_view path) noexcept -> std::optional<dsl::If>;
		[[nodiscard]] auto read_foreach_statement_body(const nlohmann::json& json, dsl::Phase phase, std::string_view path) noexcept -> std::optional<dsl::ForEach>;

		// =====================================================================================
		// dsl::Expression
		// =====================================================================================

		[[nodiscard]] auto read_expression(const nlohmann::json& json, dsl::TypeId expected, std::string_view path) noexcept -> std::optional<dsl::Expression>;

		[[nodiscard]] auto read_literal_number_expression(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_literal_boolean_expression(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_literal_symbol_expression(const nlohmann::json& json, dsl::TypeId expected, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_enum_set_constant_expression(const nlohmann::json& json, dsl::TypeId expected, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_binding_ref_expression(const nlohmann::json::const_iterator& binding, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_call_expression(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_boolean_operation_expression(
			const nlohmann::json::const_iterator& operation,
			dsl::BooleanOperator op,
			std::string_view path
		) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_compare_operation_expression(
			const nlohmann::json::const_iterator& operation,
			dsl::CompareOperator op,
			std::string_view path
		) noexcept -> std::optional<dsl::Expression>;
		[[nodiscard]] auto read_arithmetic_operation_expression(
			const nlohmann::json::const_iterator& operation,
			dsl::ArithmeticOperator op,
			std::string_view path
		) noexcept -> std::optional<dsl::Expression>;

		// 零参数原语可以省略`args`;其他原语仍必须显式给出参数对象
		[[nodiscard]] auto read_call_arguments(
			const dsl::PrimitiveDefinition& primitive,
			const nlohmann::json& json,
			std::string_view path
		) noexcept -> std::optional<dsl::ExpressionList>;
		[[nodiscard]] auto read_argument_list(
			const dsl::PrimitiveDefinition& primitive,
			const nlohmann::json::const_iterator& args,
			std::string_view path
		) noexcept -> std::optional<dsl::ExpressionList>;

		// =====================================================================================
		// dsl::CardScript::identity
		// =====================================================================================

		// 标签与该类卡是否匹配:出现不合适的标签即报错
		[[nodiscard]] auto reject_tags(utility::EnumMask<domain::CardSubtype> tags, utility::EnumMask<domain::CardSubtype> forbidden, std::string_view path) noexcept -> bool;
		// 一组互斥标签里最多出现一个
		[[nodiscard]] auto reject_multiple_tags(utility::EnumMask<domain::CardSubtype> tags, utility::EnumMask<domain::CardSubtype> exclusive, std::string_view path) noexcept -> bool;

		[[nodiscard]] auto read_identity(domain::CardCode code, const nlohmann::json::const_iterator& identity, std::string_view path) noexcept -> std::optional<dsl::CardIdentity>;

		[[nodiscard]] auto read_identity_monster(
			const nlohmann::json::const_iterator& monster,
			std::string_view path,
			utility::EnumMask<domain::CardSubtype>& out_subtypes
		) noexcept -> std::optional<dsl::CardIdentity::Monster>;
		[[nodiscard]] auto read_identity_monster_pendulum(const nlohmann::json::const_iterator& pendulum, std::string_view path) noexcept -> std::optional<dsl::CardIdentity::Monster::PendulumScale>;
		[[nodiscard]] auto read_identity_monster_link_marker(const nlohmann::json::const_iterator& link_marker, std::string_view path) noexcept -> std::optional<utility::EnumMask<domain::LinkMarker>>;
		[[nodiscard]] auto read_identity_spell(
			const nlohmann::json::const_iterator& spell,
			std::string_view path,
			utility::EnumMask<domain::CardSubtype>& out_subtypes
		) noexcept -> std::optional<dsl::CardIdentity::Spell>;
		[[nodiscard]] auto read_identity_trap(
			const nlohmann::json::const_iterator& trap,
			std::string_view path,
			utility::EnumMask<domain::CardSubtype>& out_subtypes
		) noexcept -> std::optional<dsl::CardIdentity::Trap>;
		[[nodiscard]] auto read_identity_subtypes(const nlohmann::json::const_iterator& subtypes, std::string_view path) noexcept -> std::optional<utility::EnumMask<domain::CardSubtype>>;
		[[nodiscard]] auto read_identity_archetypes(const nlohmann::json::const_iterator& archetypes, std::string_view path) noexcept -> std::optional<std::vector<dsl::ArchetypeId>>;
		[[nodiscard]] auto read_identity_code_list(const nlohmann::json::const_iterator& code_list, std::string_view path) noexcept -> std::optional<std::vector<domain::CardCode>>;

		// =====================================================================================
		// dsl::CardScript::summons
		// =====================================================================================

		[[nodiscard]] auto read_summon_list(const nlohmann::json::const_iterator& summons, std::string_view path) noexcept -> std::optional<dsl::SummonProcedureList>;
		[[nodiscard]] auto read_summon(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::SummonProcedure>;

		[[nodiscard]] auto read_summon_fusion_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::FusionProcedure>;
		[[nodiscard]] auto read_summon_fusion_procedure_material(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::MaterialSpec>;
		[[nodiscard]] auto read_summon_synchro_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::SynchroProcedure>;
		[[nodiscard]] auto read_summon_xyz_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::XyzProcedure>;
		[[nodiscard]] auto read_summon_link_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::LinkProcedure>;
		[[nodiscard]] auto read_summon_ritual_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::RitualProcedure>;
		[[nodiscard]] auto read_summon_rule_special_procedure(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::RuleSpecialProcedure>;

		// 素材谓词:在 scoped card 作用域内读取 bool 表达式;候选用 `$` 原语
		[[nodiscard]] auto read_summon_material_expression(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::Expression>;

		// =====================================================================================
		// dsl::CardScript::effects
		// =====================================================================================

		[[nodiscard]] auto read_effect_list(const nlohmann::json::const_iterator& effects, std::string_view path) noexcept -> std::optional<dsl::EffectList>;
		[[nodiscard]] auto read_effect_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::EffectBody>;

		[[nodiscard]] auto read_activated_effect_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::ActivatedEffect>;
		[[nodiscard]] auto read_activated_effect_activation(const nlohmann::json::const_iterator& activation, std::string_view path) noexcept -> std::optional<dsl::ActivationKind>;
		[[nodiscard]] auto read_activated_effect_activation_trigger_source_list(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::TriggerSourceList>;
		[[nodiscard]] auto read_activated_effect_activation_trigger_source(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::TriggerSource>;
		[[nodiscard]] auto read_activated_effect_activation_trigger_spec(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::TriggerSpec>;

		[[nodiscard]] auto read_static_effect_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::StaticEffect>;
		[[nodiscard]] auto read_static_effect_modifier(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::StaticModifier>;

		[[nodiscard]] auto read_unclassified_special_summon_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::UnclassifiedSpecialSummon>;

		[[nodiscard]] auto read_normal_summon_permission_body(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::NormalSummonPermission>;

		[[nodiscard]] auto read_effect_usage_restriction(const nlohmann::json::const_iterator& usage, std::string_view path) noexcept -> std::optional<dsl::UsageRestriction>;
		[[nodiscard]] auto read_effect_properties(const nlohmann::json& json, std::string_view path) noexcept -> std::optional<utility::EnumMask<dsl::EffectProperty>>;

		// =====================================================================================
		// dsl::CardScript::states
		// =====================================================================================

		[[nodiscard]] auto read_state_list(const nlohmann::json::const_iterator& states, std::string_view path) noexcept -> std::optional<dsl::StateDeclarationList>;

		// =====================================================================================
		// 
		// =====================================================================================

		CardReaderJson() noexcept;

		// 仅内部移动
		CardReaderJson(CardReaderJson&&) noexcept = default;
		auto operator=(CardReaderJson&&) noexcept -> CardReaderJson& = default;

	public:
		// 不可复制
		CardReaderJson(const CardReaderJson&) noexcept = delete;
		auto operator=(const CardReaderJson&) noexcept -> CardReaderJson& = delete;

		~CardReaderJson() noexcept = default;

		[[nodiscard]] static auto instance() noexcept -> CardReaderJson&;

		// 读取产生的诊断(不会清除)(按产生顺序;空 = 无错误)
		[[nodiscard]] auto diagnostics() const noexcept -> const Diagnostics&;

		// 获取产生的诊断
		[[nodiscard]] auto take_diagnostics() noexcept -> Diagnostics;

		// 读取卡牌脚本
		[[nodiscard]] auto read_card_script(domain::CardCode code, const nlohmann::json& json, std::string_view path) noexcept -> std::optional<dsl::CardScript>;
	};
}
