#pragma once

#include <optional>
#include <vector>

#include <cg/domain/card.hpp>
#include <cg/domain/field.hpp>
#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>
#include <cg/domain/reason.hpp>
#include <cg/domain/summon.hpp>

#include <cg/state/slot.hpp>

#include <cg/dsl/effect_ref.hpp>

namespace cg::state
{
	class Modify;

	class CardInstance
	{
	public:
		class MoveProvenance
		{
		public:
			// 移动前的控制者
			domain::Player controller;
			// 移动原因
			utility::EnumMask<domain::Reason> reason;
			// 移动发生的回合
			domain::TurnId turn_id;
			// 移动前位置
			domain::Placement placement;
			// 导致移动的效果(卡密 + 脚本内下标);非效果导致的移动为空
			std::optional<dsl::EffectRef> effect;

			[[nodiscard]] constexpr auto operator==(const MoveProvenance&) const noexcept -> bool = default;
		};

		class SummonRecord
		{
		public:
			// 当前控制者
			domain::Player controller;
			// 召唤方式
			domain::SummonMethod method;
			// 召唤发生的回合
			domain::TurnId turn_id;
			// 召唤前的位置
			domain::Placement from;
			// 召唤使用的素材
			reference_slots_type materials;

			[[nodiscard]] constexpr auto operator==(const SummonRecord&) const noexcept -> bool = default;
		};

	private:
		// 卡密;空 = 该视角下不可知(里侧卡)
		std::optional<domain::CardCode> code_;

		// 拥有者
		domain::Player owner_;
		// 控制者
		domain::Player controller_;
		// 当前位置
		domain::Placement placement_;

		// 当前持有的超量素材
		reference_slots_type overlays_;

		// 表侧存在周期:离场或翻里侧时递增
		// 用于 dsl::UsageKind::ONCE_PER_CARD 的限制;控制权转移不改变该值
		// 类型为 flow::Duel::UsageOncePerCard::generation_type
		std::uint32_t face_up_generation_;

		// 是否曾经完成正规召唤
		bool properly_summoned_;
		// 是否为衍生物
		bool token_;
		// 禁止攻击的回合(离场或重新召唤时清除)
		std::optional<domain::TurnId> cannot_attack_turn_;
		// 本回合已宣言攻击
		std::optional<domain::TurnId> attacked_turn_;

		// 最近一次移动前的快照
		MoveProvenance move_;
		// 最近一次召唤的记录
		SummonRecord summon_;

	public:
		explicit CardInstance(domain::Player owner, std::optional<domain::CardCode> code = std::nullopt) noexcept;

		CardInstance(const CardInstance&) noexcept = delete;
		auto operator=(CardInstance&) noexcept -> CardInstance& = delete;
		CardInstance(CardInstance&&) noexcept = default;
		auto operator=(CardInstance&&) noexcept -> CardInstance& = default;

		~CardInstance() noexcept = default;

		// [[nodiscard]] auto operator==(const CardInstance& other) const noexcept -> bool;

		// ================================================================
		// 卡密
		// ================================================================

		// 该视角下是否知道卡密(里侧卡为false)
		[[nodiscard]] auto has_code() const noexcept -> bool;

		// 卡密;不可知时为空
		[[nodiscard]] auto code() const noexcept -> std::optional<domain::CardCode>;

		// ================================================================
		// 实例信息
		// ================================================================

		// 卡牌拥有者
		[[nodiscard]] auto owner() const noexcept -> domain::Player;

		// 卡牌控制者
		[[nodiscard]] auto controller() const noexcept -> domain::Player;

		// 卡牌当前位置
		[[nodiscard]] auto placement() const noexcept -> const domain::Placement&;

		// ================================================================
		// 运行时状态
		// ================================================================

		// 卡牌当前持有的超量素材
		[[nodiscard]] auto overlays() const noexcept -> const reference_slots_type&;

		// 当前表侧存在周期(离场/翻里侧后递增)
		[[nodiscard]] auto face_up_generation() const noexcept -> std::uint32_t;

		// 是否曾经完成正规召唤
		[[nodiscard]] auto properly_summoned() const noexcept -> bool;

		// 是否为衍生物
		[[nodiscard]] auto is_token() const noexcept -> bool;

		// 是否因当前回合的持续效果不能攻击
		[[nodiscard]] auto cannot_attack(domain::TurnId turn_id) const noexcept -> bool;

		// 本回合是否已经宣言攻击
		[[nodiscard]] auto has_attacked(domain::TurnId turn_id) const noexcept -> bool;

		// 最近一次移动前的快照
		[[nodiscard]] auto move_provenance() const noexcept -> const MoveProvenance&;

		// 最近一次召唤的记录
		[[nodiscard]] auto summon_record() const noexcept -> const SummonRecord&;

		// ================================================================
		// 状态变更
		// ================================================================

		class ModifyData
		{
			friend Modify;

		public:
			std::reference_wrapper<CardInstance> card;

		private:
			explicit ModifyData(CardInstance& card) noexcept;

			[[nodiscard]] auto self() noexcept -> CardInstance&;

		public:
			// 设置卡密(里侧转为表侧)
			auto set_code(domain::CardCode code) noexcept -> void;

			// 设置卡牌控制者
			auto set_controller(domain::Player controller) noexcept -> void;

			// 设置卡牌当前位置
			auto set_placement(domain::Placement placement) noexcept -> void;

			// 添加超量素材
			auto add_overlay(const CardInstance& material) noexcept -> void;

			// 移除超量素材
			auto remove_overlay(const CardInstance& material) noexcept -> bool;

			// 禁止在指定回合攻击
			auto prevent_attack(domain::TurnId turn_id) noexcept -> void;

			// 记录本回合已宣言攻击
			auto mark_attacked(domain::TurnId turn_id) noexcept -> void;

			// 设置移动来源
			auto set_move_provenance(const MoveProvenance& provenance) noexcept -> void;

			// 设置召唤记录
			auto set_summon_record(SummonRecord record, utility::EnumMask<domain::CardSubtype> subtypes) noexcept -> void;
		};
	};

	// https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2024/p2944r3.html
	[[nodiscard]] inline auto operator==(const CardInstance& lhs, const CardInstance& rhs) noexcept -> bool
	{
		return &lhs == &rhs;
	}
}
