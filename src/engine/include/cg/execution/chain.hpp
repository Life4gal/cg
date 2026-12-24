#pragma once

#include <cg/domain/effect.hpp>

#include <cg/dsl/effect.hpp>

#include <cg/state/card.hpp>

#include <cg/execution/context.hpp>

namespace cg::execution
{
	// 一个链环(激活时产生的绑定保存在context中)
	// - 手动发动(卡发动/启动/诱发即时)与触发发动共用此结构
	class ChainLink
	{
	public:
		enum class Flag : std::uint8_t
		{
			// 发动被无效
			ACTIVATION_NEGATED,
			// 效果被无效
			EFFECT_NEGATED,
			// 本环建立了互斥选择
			MUTEX_INSERTED,
		};

	private:
		// 连锁标志
		utility::EnumMask<Flag> flags_;

		// 发动者
		domain::Player controller_;
		// 发动时的咒文速度(结算/展示用)
		domain::EffectSpeed speed_;

		// 该卡牌的哪一个效果
		// 效果引用分开存放,下标与标志共用对齐空间(相比于直接dsl::EffectRef)
		dsl::EffectRef::index_type index_;
		// 效果所属的卡牌
		domain::CardCode code_;
		// 支付前建立关联,来源作为代价离开原区域时失效
		state::CardRelation source_;

		// 发动时产生的绑定
		Context context_;

	public:
		ChainLink(
			const domain::Player controller,
			const domain::EffectSpeed speed,
			const state::reference_slot_type source,
			const dsl::EffectRef effect,
			Context context
		) noexcept
			: controller_{controller},
			  speed_{speed},
			  index_{effect.index},
			  code_{effect.code},
			  source_{source},
			  context_{std::move(context)}
		{
			context_.chain = {};
		}

		[[nodiscard]] auto activation_negated() const noexcept -> bool
		{
			return flags_.contains(Flag::ACTIVATION_NEGATED);
		}

		auto negate_activation() noexcept -> void
		{
			flags_.add_with(Flag::ACTIVATION_NEGATED);
		}

		[[nodiscard]] auto effect_negated() const noexcept -> bool
		{
			return flags_.contains(Flag::EFFECT_NEGATED);
		}

		auto negate_effect() noexcept -> void
		{
			flags_.add_with(Flag::EFFECT_NEGATED);
		}

		[[nodiscard]] auto mutex_inserted() const noexcept -> bool
		{
			return flags_.contains(Flag::MUTEX_INSERTED);
		}

		auto insert_mutex() noexcept -> void
		{
			flags_.add_with(Flag::MUTEX_INSERTED);
		}

		auto remove_mutex() noexcept -> void
		{
			flags_.remove_with(Flag::MUTEX_INSERTED);
		}

		[[nodiscard]] auto controller() const noexcept -> domain::Player
		{
			return controller_;
		}

		[[nodiscard]] auto speed() const noexcept -> domain::EffectSpeed
		{
			return speed_;
		}

		[[nodiscard]] auto source() const noexcept -> state::reference_slot_type
		{
			return source_.card();
		}

		[[nodiscard]] auto source_relation() const noexcept -> const state::CardRelation&
		{
			return source_;
		}

		[[nodiscard]] auto effect_ref() const noexcept -> dsl::EffectRef
		{
			return {.code = code_, .index = index_};
		}

		template<typename Self>
		[[nodiscard]] auto context(this Self&& self) noexcept -> decltype(auto)
		{
			// 要推导出返回引用类型,必须加`()`
			return (std::forward<Self>(self).context_);
		}
	};

	// 连锁;下标 0 = Chain Link 1,结算时逆序
	class Chain : public std::vector<ChainLink>
	{
	public:
		using vector::vector;

		// 候选试判与支付前复核共用,不写入卡片或玩家的次数记录
		[[nodiscard]] auto allows_activation(state::reference_slot_type source, dsl::EffectRef effect, const dsl::UsageRestriction& usage) const noexcept -> bool;

		// 在结算用的链上回填各环位置,结算期间不再移动这条链
		auto build() noexcept -> void;

		[[nodiscard]] auto collect_event_windows() const noexcept -> EventWindowList;

		[[nodiscard]] auto collect_actions() const noexcept -> PendingActionList;
	};
}
