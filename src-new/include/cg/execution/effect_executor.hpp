#pragma once

#include <expected>
#include <span>

#include <cg/content/card_set.hpp>

#include <cg/execution/chain.hpp>
#include <cg/execution/decision_driver.hpp>
#include <cg/execution/effect.hpp>
#include <cg/execution/disclosure.hpp>
#include <cg/execution/interpreter.hpp>
#include <cg/execution/card_state_resolver.hpp>

namespace cg::flow
{
	class Duel;
}

namespace cg::execution
{
	// 每局持有一份脚本集合、解释器和属性解析器
	// 响应窗口及逐环待办由Duel处理
	class EffectExecutor
	{
		friend flow::Duel;

	public:
		//

	private:
		std::reference_wrapper<state::State> state_;

		content::CardSet card_set_;
		DisclosureList disclosures_;
		std::reference_wrapper<const DecisionDriver> decisions_;
		Interpreter interpreter_;
		CardStateResolver state_resolver_;

		// 诱发效果和有指定时点的卡片发动共用事件源与时点条件
		[[nodiscard]] auto matches(const dsl::TriggerSpec& spec, Context& context) const noexcept -> bool;

		// 试判与实付使用同一套代价和取对象语句,由 context.mode 区分
		[[nodiscard]] auto pay_and_target(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> Task<ActivationCheck>;

		[[nodiscard]] auto commit_link_task(Chain& chain, ChainLink link) const noexcept -> Task<ActivationCheck>;
		[[nodiscard]] auto resolve_effect_task(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> Task<std::optional<Resolution>>;
		[[nodiscard]] auto resolve_link_task(ChainLink& link) const noexcept -> Task<std::optional<Resolution>>;
		[[nodiscard]] auto build_chain_task(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> Task<std::expected<void, domain::RejectReason>>;

	public:
		explicit EffectExecutor(state::State& state, std::mt19937_64& random, const DecisionDriver& decisions, content::CardSet cards) noexcept;

		// 静态修饰会回调解释器,两者必须始终引用本局的对象
		EffectExecutor(const EffectExecutor&) noexcept = delete;
		auto operator=(const EffectExecutor&) noexcept -> EffectExecutor& = delete;
		EffectExecutor(EffectExecutor&&) noexcept = delete;
		auto operator=(EffectExecutor&&) noexcept -> EffectExecutor& = delete;

		~EffectExecutor() noexcept = default;

		[[nodiscard]] auto card_set() const noexcept -> const content::CardSet&;
		[[nodiscard]] auto state_resolver() const noexcept -> const CardStateResolver&;
		[[nodiscard]] auto interpreter() const noexcept -> const Interpreter&;
		[[nodiscard]] auto take_disclosures() noexcept -> DisclosureList;

		// 收集同一时点多个事件触发的全部效果
		// - 同一效果每批取首个匹配事件,不同批次分别保留到选择和入链
		[[nodiscard]] auto collect_triggered(std::span<const EventWindow> windows, domain::Player turn_player) const noexcept -> TriggeredEffectList;
		[[nodiscard]] auto collect_triggered(const EventWindow& window, domain::Player turn_player) const noexcept -> TriggeredEffectList;

		// 能否发动:条件成立 + 代价可支付 + 对象可选定
		// - 在 Context 副本上干跑三段,不询问玩家、不留下绑定
		// - INFEASIBLE 时给出拒绝理由;UNKNOWN 表示需要本地未知信息(投影执行)
		[[nodiscard]] auto can_activate(const dsl::ActivatedEffect& effect, const Context& context) const noexcept -> ActivationCheck;

		// 激活(condition → cost → target);不执行效果处理
		// - 通过只读判定后,实际支付代价并选取对象
		[[nodiscard]] auto activate(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> bool;

		// 通过发动判定后,按入链前的局面支付并取对象。成功才追加链环并登记次数。
		[[nodiscard]] auto commit_link(Chain& chain, ChainLink link) const noexcept -> ActivationCheck;

		// 效果体开始时确认对象关联,不重新检查发动条件
		[[nodiscard]] auto resolve_effect(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>;

		// 逆序结算整条连锁,遇到执行失败或决胜时直接返回该环的结果
		[[nodiscard]] auto resolve(Chain& chain) const noexcept -> std::optional<Resolution>;

		// 两个整链入口都在退出前确认使用次数,提前终止时保留已成立的发动
		auto finish_uses(const Chain& chain, bool completed) const noexcept -> void;

		// 只处理已发动的效果体,不重新检查发动条件(如发动后卡组余量可能已改变)
		// - 被无效的环返回空败方集合,流程层确认未决胜后才执行待办动作并继续下一环
		[[nodiscard]] auto resolve_link(ChainLink& link) const noexcept -> std::optional<Resolution>;

		// 执行一张发动类效果:condition → cost → target → resolve
		[[nodiscard]] auto execute(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> std::optional<Resolution>;

		// 按已选顺序逐环追加诱发效果,错误时保留已经成立的前环
		[[nodiscard]] auto build_chain(Chain& chain, const TriggeredEffectList& triggered) const noexcept -> std::expected<void, domain::RejectReason>;
	};
}
