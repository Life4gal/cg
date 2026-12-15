#pragma once

#include <expected>
#include <random>
#include <span>

#include <cg/utility/inline_vector.hpp>

#include <cg/domain/field.hpp>
#include <cg/domain/win.hpp>

#include <cg/execution/value.hpp>
#include <cg/execution/effect.hpp>
#include <cg/execution/chain.hpp>
#include <cg/execution/decision.hpp>
#include <cg/execution/context.hpp>
#include <cg/execution/card_state_resolver.hpp>

#include <cg/content/card_set.hpp>

namespace cg::state
{
	class State;
}

namespace cg::dsl
{
	// statement
	class ActionCall;
	class Statement;
	class StatementList;

	// expression
	class PrimitiveCall;
	class Expression;
	class ExpressionList;

	// effect
	class StaticModifier;

	// vocabulary
	class PrimitiveDefinition;
}

namespace cg::execution
{
	class Selector;

	// ================================================================
	// 解释器:把卡脚本跑在状态上
	// 只做"单环"的事:激活、结算、触发匹配、连锁构筑;
	// 时点推进/SEGOC 决策归 flow 层
	// ================================================================

	class Interpreter
	{
	public:
		// 原语实参(位置参数)
		// - 小容量内联,避免每次原语调用一次堆分配
		using argument_list_type = utility::InlineVector<std::optional<Value>, 6>;

	private:
		enum class StatementFlow : std::uint8_t
		{
			CONTINUE,
			RETURN,
		};

		// 解释器将本次处理产生的败方交给流程层,由Duel记录最终胜负
		class Resolution
		{
		public:
			// 空集表示本次处理未决胜,双方同时败北则为平局
			utility::EnumMask<domain::Player> losers;
			// 仅当losers非空时有意义
			domain::WinReason reason;
		};

		// 控制流与胜负相互独立:Guard可以正常返回,抽卡不足仍可按实抽数继续处理
		class StatementResult
		{
		public:
			StatementFlow flow;
			Resolution resolution;

			StatementResult(const StatementFlow flow, const Resolution resolution) noexcept
				: flow{flow},
				  resolution{resolution} {}

			StatementResult() noexcept
				: StatementResult{StatementFlow::CONTINUE, {}} {}

			// 同一段只支持一种败因,无法合并时交由调用方报告结算错误
			[[nodiscard]] auto append(const StatementResult& next) noexcept -> bool;
		};

		using primitive_handler_type = auto (Interpreter::*)(const dsl::PrimitiveDefinition&, const dsl::PrimitiveCall&, Context&) const noexcept -> std::optional<Value>;
		using primitive_handlers_type = std::array<primitive_handler_type, dsl::vocabulary_table.size()>;

		// Primitive -> 处理函数
		[[nodiscard]] static auto make_invoke_handlers() noexcept -> primitive_handlers_type;

		// 引用flow::Duel的state::State
		std::reference_wrapper<state::State> state_;
		// 引用flow::Duel的std::mt19937_64
		std::reference_wrapper<std::mt19937_64> random_;
		// 引用创建flow::Duel时指定的Selector
		std::reference_wrapper<Selector> selector_;

		// 当前用到的所有脚本
		content::CardSet card_set_;

		// 卡牌状态解析器
		CardStateResolver state_resolver_;

		[[nodiscard]] auto players_of(const Context& context, EnumMask mask) const noexcept -> std::vector<domain::Player>;
		[[nodiscard]] auto collect(std::span<const domain::Player> players, utility::EnumMask<domain::Zone> zones) const noexcept -> Group;
		[[nodiscard]] auto select(const Context& context, const Group& candidates, std::size_t min, std::size_t max) const noexcept -> std::optional<Group>;
		[[nodiscard]] auto candidates_for(const dsl::PrimitiveCall& call, const argument_list_type& args, std::size_t filter_index, Context& context) const noexcept -> std::optional<Group>;

		[[nodiscard]] auto evaluate_arguments(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<argument_list_type>;
		[[nodiscard]] auto invoke(const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

		// null-opt表示执行失败,RETURN逐层传到本段入口,不影响下一段或下一环
		[[nodiscard]] auto execute_action(const dsl::ActionCall& call, Context& context) const noexcept -> std::optional<StatementResult>;
		// null-opt表示执行失败,RETURN逐层传到本段入口,不影响下一段或下一环
		[[nodiscard]] auto execute_statements(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<StatementResult>;

		// 试判与实付使用同一套代价和取对象语句,由 context.mode 区分
		[[nodiscard]] auto pay_and_target(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> ActivationCheck;

		// 同时破坏时先统一检查抗性,再移动并记录事件
		auto destroy_cards(std::span<const state::reference_slot_type> cards, domain::Reason reason, Context& context) const noexcept -> void;
		// null-opt表示执行错误,false表示本次未能无效,true才允许继续处理依赖无效成功的操作
		[[nodiscard]] auto try_negate(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context, ChainLink::Flag flag) const noexcept -> std::optional<bool>;

		// ===========================================================
		// 原语
		// ===========================================================

		[[nodiscard]] auto find_cards(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto exists_matching(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		// pick_cost / pick_target / pick_resolution 共用
		[[nodiscard]] auto pick(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto discard(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto reveal(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto send_to_graveyard(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto return_to_deck(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto release(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

		// 谓词
		[[nodiscard]] auto is_code(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_card_type(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_card_type(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_card_subtype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_card_subtype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_attribute(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_attribute(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_race(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_race(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_archetype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_archetype(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_is_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto can_change_to_face_down(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_in_zone(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto is_face_up(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto meets_revive_limit(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto sent_to_graveyard_this_turn(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto summoned_from_hand(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

		// 查询
		[[nodiscard]] auto level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_level(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto defense(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto origin_defense(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto this_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto candidate_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto chain_exists(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto chain_is_card_activation(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto event_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto event_cards(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto event_amount(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto event_player(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto group_size(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto sole_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto equipped_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto has_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto state_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto has_player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

		// 动作
		[[nodiscard]] auto draw(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto add_to_hand(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto grant_normal_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto banish(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto effect_damage(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto recover_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto pay_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto pay_half_life(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto change_position(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto prevent_attack_this_turn(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto set_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto set_state_card(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto set_player_state(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto grant_numeric_property(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto negate_effects(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto cannot_activate_effects(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto special_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto ritual_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

		// 无效化:作用于当前 link 的前一环(它直接响应的那一环)
		[[nodiscard]] auto negate_activation(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto negate_activation_and_destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto negate_effect(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		[[nodiscard]] auto negate_effect_and_destroy(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		// 按本环的召唤宣言登记无效事件,由流程层确定召唤结果
		[[nodiscard]] auto negate_summon(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		// 变更进行中攻击的攻击对象:不直接改状态,产出待执行动作交给流程层
		[[nodiscard]] auto change_attack_target(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;
		// 无效进行中的攻击:只产出待执行动作
		[[nodiscard]] auto negate_attack(const dsl::PrimitiveDefinition& definition, const dsl::PrimitiveCall& call, Context& context) const noexcept -> std::optional<Value>;

	public:
		explicit Interpreter(state::State& state, std::mt19937_64& random, Selector& selector, content::CardSet cards) noexcept;

		// 当前脚本快照
		[[nodiscard]] auto card_set() const noexcept -> const content::CardSet&;

		// ================================================================
		// 执行入口(flow 层)
		// ================================================================

		// ============================
		// 对局状态读取
		// ============================

		// 有效值(印刷值 + 静态修饰)解析器
		[[nodiscard]] auto state_resolver() const noexcept -> const CardStateResolver&;

		// ============================
		// 求值(供 flow 层读取脚本中的表达式/语句)
		// ============================

		[[nodiscard]] auto evaluate_list(const dsl::ExpressionList& expressions, Context& context) const noexcept -> std::optional<std::vector<Value>>;

		// flow 侧读取 procedure 的标量条件(如仪式等级)
		[[nodiscard]] auto evaluate(const dsl::Expression& expression, Context& context) const noexcept -> std::optional<Value>;

		[[nodiscard]] auto evaluate_scoped(const dsl::Expression& expression, state::reference_slot_type element, Context& context) const noexcept -> std::optional<Value>;

		// 执行一段语句(如cost/target/effect),返回null-opt表示执行失败
		// - 正常执行包括提前停止和决胜,调用方通过Resolution::losers判断是否决胜
		[[nodiscard]] auto execute(const dsl::StatementList& statements, Context& context) const noexcept -> std::optional<Resolution>;

		// 用当前上下文筛选候选卡;`$` 绑定候选(召唤素材等)
		[[nodiscard]] auto filter(const dsl::Expression& predicate, const Group& candidates, Context& context) const noexcept -> std::optional<Group>;

		// ============================
		// 触发与时点
		// ============================

		// 诱发效果和有指定时点的卡片发动共用事件源与时点条件
		[[nodiscard]] auto matches(const dsl::TriggerSpec& spec, Context& context) const noexcept -> bool;

		// 收集同一时点多个事件触发的全部效果
		// - 同一效果每批取首个匹配事件,不同批次分别保留到选择和入链
		[[nodiscard]] auto collect_triggered(std::span<const EventWindow> windows, domain::Player turn_player) const noexcept -> TriggeredEffectList;

		// 单窗口便捷重载:使用 context.event;flow 使用 span 版本
		[[nodiscard]] auto collect_triggered(const EventWindow& window, domain::Player turn_player) const noexcept -> TriggeredEffectList;

		// ============================
		// 判定(只读,不改状态)
		// ============================

		// 能否发动:条件成立 + 代价可支付 + 对象可选定
		// - 在 Context 副本上干跑三段,不消耗 Selector、不留下绑定
		// - INFEASIBLE 时给出拒绝理由;UNKNOWN 表示需要本地未知信息(投影执行)
		[[nodiscard]] auto can_activate(const dsl::ActivatedEffect& effect, const Context& context) const noexcept -> ActivationCheck;

		// ============================
		// 执行与连锁
		// ============================

		// 激活(condition → cost → target);不执行效果处理
		// - 通过只读判定后,实际支付代价并选取对象
		[[nodiscard]] auto activate(const dsl::ActivatedEffect& effect, Context& context) const noexcept -> bool;
		// 主动发动与响应已在翻面/落场前检查条件,入链时只执行支付和取对象
		[[nodiscard]] auto commit_link(const dsl::ActivatedEffect& effect, ChainLink& link, Chain& chain) const noexcept -> ActivationCheck;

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
