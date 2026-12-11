#pragma once

#include <cg/domain/effect.hpp>

#include <cg/state/slot.hpp>

#include <cg/content/card_set.hpp>

#include <cg/execution/context.hpp>

namespace cg::dsl
{
	class ActivatedEffect;
	class Effect;
}

namespace cg::execution
{
	class Chain;

	// 一条连锁(激活时产生的绑定保存在context中)
	// - 手动发动(卡发动/启动/诱发即时)与触发发动共用此结构
	// - activated为空:仅卡的发动、没有效果体(如纯静态场地魔法)
	class ChainLink
	{
		friend Chain;

	public:
		enum class Flag : std::uint8_t
		{
			// 发动被无效
			ACTIVATION_NEGATED,
			// 效果被无效
			EFFECT_NEGATED,
		};

	private:
		// 连锁标志
		utility::EnumMask<Flag> flags_;
		// 次数回滚信息:是否由本 link 建立 mutex 选择
		bool mutex_inserted_;

		// 发动者
		domain::Player controller_;
		// 发动时的咒文速度(结算/展示用)
		domain::EffectSpeed speed_;
		// 效果来源卡
		state::reference_slot_type source_;

		// 发动的效果(卡密 + 效果ID;结算时经 CardSet 解析)
		dsl::EffectRef effect_;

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
			: mutex_inserted_{false},
			  controller_{controller},
			  speed_{speed},
			  source_{source},
			  effect_{effect},
			  context_{std::move(context)} {}


		[[nodiscard]] auto activation_negated() const noexcept -> bool
		{
			return flags_.contains(Flag::ACTIVATION_NEGATED);
		}

		[[nodiscard]] auto effect_negated() const noexcept -> bool
		{
			return flags_.contains(Flag::EFFECT_NEGATED);
		}

		[[nodiscard]] auto mutex_inserted() const noexcept -> bool
		{
			return mutex_inserted_;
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
			return source_;
		}

		[[nodiscard]] auto effect_ref() const noexcept -> dsl::EffectRef
		{
			return effect_;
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

		// 无效某一环的发动(0 = Chain Link 1)
		auto negate_activation(size_type index) noexcept -> bool;

		// 无效某一环的效果(0 = Chain Link 1)
		auto negate_effect(size_type index) noexcept -> bool;

		// 由流程层在激活成功后回填 usage/mutex 记账(0 = Chain Link 1)
		auto set_mutex_inserted(size_type index, bool inserted) noexcept -> bool;

		// 完成链构建(设置所有连锁的索引)
		auto build() noexcept -> void;

		[[nodiscard]] auto collect_event_windows() const noexcept -> EventWindowList;

		[[nodiscard]] auto collect_actions() const noexcept -> PendingActionList;
	};
}
