#pragma once

#include <array>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include <cg/domain/field.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/state.hpp>

#include <cg/content/card_set.hpp>

#include <cg/execution/decision_driver.hpp>
#include <cg/execution/effect_executor.hpp>
#include <cg/execution/normal_summon.hpp>

#include <cg/flow/outcome.hpp>
#include <cg/flow/rejection.hpp>
#include <cg/flow/handle.hpp>
#include <cg/flow/battle.hpp>
#include <cg/flow/priority.hpp>
#include <cg/flow/turn.hpp>
#include <cg/flow/catalog.hpp>
#include <cg/flow/snapshot.hpp>
#include <cg/flow/observation.hpp>
#include <cg/flow/duel_config.hpp>

namespace cg::flow
{
	class DuelSession;
	class NormalSummonChoice;
	class SpecialSummonProcedure;

	// 最小决斗驱动:状态 + 回合/阶段/战斗 + 核心动作 + 卡脚本执行
	// - 引擎内部一律用state::reference_slot_type;Handle只在边界(投影/快照)
	// - 动作入口先判定再执行,发动后的结算错误由settle_chain单独上报,不自动回滚
	class Duel
	{
		friend DuelSession;

	public:
		// 没有诱发入链时的快速效果发动机会
		// 已有连锁始终由末环发动者的对方先响应
		enum class FreeChain : std::uint8_t
		{
			// 回合玩家优先
			TURN_PLAYER,
			// 首轮由对方优先,链后恢复回合玩家优先
			OPPONENT,
			// 首轮不开放,链后由回合玩家优先
			AFTER_CHAIN,
			// 所有轮次均不开放
			NONE,
		};

		// 一次进行中的攻击(宣言之后、结算之前)
		// - 生命周期:ATTACK_DECLARED时点 → 响应窗口(可能嵌套) → 卷回 → 结算
		class PendingAttack
		{
		public:
			// 宣言时的攻击对象(空 = 直接攻击)
			std::optional<state::reference_slot_type> declared_target;
			// 当前攻击对象(可被效果变更;空 = 直接攻击)
			std::optional<state::reference_slot_type> target;
			// 宣言时对方场上的怪兽数(卷回判定用)
			std::size_t opponent_monsters;
			// 这次攻击是否已被效果无效
			bool negated{false};
		};

	private:
		// 只在响应期间借用调用方的链,结算和嵌套响应各自持有自己的链
		class ChainWindow
		{
		public:
			std::reference_wrapper<execution::Chain> chain;
			Priority priority;
			// 仅用于退出请求的空链提示,不产生阶段入口事件
			std::optional<domain::Phase> exiting_phase;

			[[nodiscard]] auto matches_hint(
				std::span<const dsl::HintTiming> hints,
				const execution::EventWindowList& windows,
				domain::Player turn_player
			) const noexcept -> bool;
		};

		// 宣言时的攻击怪兽和响应期间可变的攻击对象
		class AttackWindow
		{
		public:
			state::CardRelation attacker;
			PendingAttack attack;

			[[nodiscard]] auto interrupted(domain::Player player, const execution::PendingEventList& events) const noexcept -> bool;
		};

		// 回合内状态(每回合开始时重置)
		class TurnState
		{
		public:
			// 是否已进行通常召唤
			bool normal_summoned = false;
			// 本回合是否已进入过战斗阶段
			bool entered_battle_phase = false;
			// 仅保存效果外手续的卡名限次,未分类效果沿用实例的效果使用记录
			std::array<std::vector<domain::CardCode>, 2> limited_special_summons;
			// 本回合已攻击过的怪兽
			std::vector<state::reference_slot_type> attacked_monsters;
		};

		// 从宣言到结果确定期间保留出场前的位置、素材和成功后才登记的限次
		class SummonAttempt
		{
		public:
			state::reference_slot_type card;
			domain::SummonMethod method;
			domain::Placement from;
			state::reference_slots_type materials;
			std::optional<dsl::SpecialSummonRoute> limit;
		};

		class ChainCandidates
		{
		public:
			std::vector<execution::ChainResponseChoice> choices;
			bool has_hint;
		};

		// 时点回流的实现保险丝(不是规则上限)
		constexpr static std::size_t max_timing_rounds = 32;
		// 规则:结束阶段,回合玩家手牌超过 6 张的部分自选弃掉
		constexpr static std::size_t max_hand_count = 6;

		// ================================================================
		// 初始化
		// ================================================================

		DuelConfig config_;
		bool initialized_;

		// ================================================================
		// 流程
		// ================================================================

		Battle battle_;
		Turn turn_;

		// ================================================================
		// 游戏状态
		// ================================================================

		state::State state_;
		std::mt19937_64 random_;

		// ================================================================
		// 外部驱动
		// ================================================================

		// 唯一规则决策入口;会话等待外部答复,离线入口在挂起后自动答复
		execution::DecisionDriver decisions_;

		// ================================================================
		// 卡脚本与执行
		// ================================================================

		execution::EffectExecutor executor_;

		// ================================================================
		// 边界与句柄
		// ================================================================

		HandleTable handles_;

		// ================================================================
		// 流程状态
		// ================================================================

		// 当前优先权窗口(空 = 不在窗口里;发起者/持有者都由它自己回答)
		std::optional<ChainWindow> chain_window_;
		// 仅在宣言响应期间借用本次攻击,中止时解除关联
		AttackWindow* pending_attack_;
		// 当前正在处理的时点事件(判定"发动时点"要用;嵌套时点结束后恢复)
		execution::EventWindowList current_windows_;

		// ================================================================
		// 回合内状态 / 胜负
		// ================================================================

		TurnState turn_state_;
		std::optional<Outcome> outcome_;

		// ================================================================
		// ---- 初始化与回合 ----
		// ================================================================

		// 建立双方卡组(实例 + 登记句柄 + 洗切)
		auto build_decks() noexcept -> void;
		// 抽初始手牌
		auto draw_initial_hands() noexcept -> void;
		// 回合边界:同步回合信息、重置回合内状态、处理抽卡阶段
		auto begin_turn() noexcept -> execution::Task<result_type<>>;
		// 进入阶段时打开该阶段的期间时点
		auto open_current_phase_window() noexcept -> execution::Task<result_type<>>;
		// 抽卡阶段入场:抽 1(先手第一回合不抽);卡组耗尽判负
		auto enter_draw_phase() noexcept -> execution::Task<result_type<>>;
		// 结束阶段的规则处理:回合玩家手牌超过上限的部分自选弃掉
		auto enforce_hand_limit() noexcept -> execution::Task<result_type<>>;

		// ================================================================
		// ---- 召唤辅助 ----
		// ================================================================

		[[nodiscard]] auto check_summon_phase() const noexcept -> result_type<>;
		// 主动召唤额外检查阶段、回合与次数,落点按解放后的局面判断
		[[nodiscard]] auto normal_summon_checks(state::reference_slot_type card, domain::FieldColumn column, std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>;
		// 只执行已经校验的主动召唤,祭品引用由协程保留至召唤结果确定
		auto place_normal_summon(
			state::reference_slot_type card,
			domain::FieldColumn column,
			domain::NormalSummonType type,
			state::reference_slots_type tributes
		) noexcept -> execution::Task<result_type<>>;
		[[nodiscard]] auto prepare_special_summon(const SpecialSummonAction& action) const noexcept -> result_type<SpecialSummonProcedure>;
		auto place_special_summon(SpecialSummonProcedure procedure) noexcept -> execution::Task<result_type<>>;
		// 召唤宣言响应和结果处理,成功或无效事件交给调用方统一开时点
		auto resolve_summon(SummonAttempt attempt, execution::EventWindowList& windows, result_type<>& decision) noexcept -> execution::Task<result_type<>>;
		// 玩家直接进行的召唤,结果确定后立即开时点
		auto finish_summon(SummonAttempt attempt, execution::EventWindowList windows = {}) noexcept -> execution::Task<result_type<>>;
		// 放置成功后返回实际解放的祭品,由调用方决定是否开放召唤无效窗口
		auto place_additional_normal_summon(
			const NormalSummonChoice& summon,
			execution::PendingEventList& events
		) noexcept -> execution::Task<std::optional<state::reference_slots_type>>;

		// ================================================================
		// ---- 魔陷辅助 ----
		// ================================================================

		// 手牌魔法通过发动判定后,先确定落点再支付代价、选择对象
		auto place_hand_spell(state::reference_slot_type card) noexcept -> execution::Task<result_type<>>;
		// 结算后是否送墓(通常魔法/速攻魔法;永续/装备/场地留场)
		[[nodiscard]] auto resolves_to_graveyard(state::reference_slot_type card) const noexcept -> bool;

		// ================================================================
		// ---- 连锁 ----
		// ================================================================

		[[nodiscard]] auto can_start_end_phase_effect() const noexcept -> bool;
		// 连锁窗口的候选(已按速度与判定过滤)
		[[nodiscard]] auto chain_candidates() const noexcept -> ChainCandidates;
		// 把一环加入连锁(执行 condition → cost → target,不结算)
		auto append_chain_link(execution::Chain& chain, state::reference_slot_type source, dsl::EffectRef effect) noexcept -> execution::Task<result_type<>>;
		// 连锁窗口:双方轮流获得优先权,连续放过(或达到环数上限)则关闭
		auto run_chain_window(ChainWindow window) noexcept -> execution::Task<result_type<>>;
		// 玩家主动发动或请求退出阶段:响应结束后结算已成立的链,处理链后时点
		auto resolve_chain(ChainWindow window) noexcept -> execution::Task<result_type<>>;

		// ================================================================
		// ---- 结算 ----
		// ================================================================

		// 连锁正常结束后通过windows交回事件,中途决胜则不再开启下一轮时点
		// decision保留首次响应错误,返回值只报告结算失败
		auto settle_chain(execution::Chain& resolving, execution::EventWindowList& windows, result_type<>& decision) noexcept -> execution::Task<result_type<>>;
		// 处理本环的动作,连锁 1 选出的怪兽留到连锁结束后召唤
		auto perform_pending_actions(execution::Context& context, std::vector<NormalSummonChoice>& after_chain) noexcept -> execution::Task<void>;

		// ================================================================
		// ---- 战斗辅助 ----
		// ================================================================

		// 攻击者可否攻击宣言(阶段/控制者/表侧攻击/本回合未攻击)
		[[nodiscard]] auto attack_checks(state::reference_slot_type attacker) const noexcept -> result_type<>;
		// 宣言和卷回共用直击资格,卷回时攻击次数已经消耗
		[[nodiscard]] auto direct_attack_allowed(state::reference_slot_type attacker, bool opponent_empty) const noexcept -> bool;

		// ================================================================
		// ---- 战斗 ----
		// ================================================================

		// 攻击宣言流程(直接攻击传空目标):标记已攻击 → ATTACK_DECLARED 时点 → 响应窗口 → 卷回 → 结算
		auto resolve_attack(state::reference_slot_type attacker, std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>;
		// false 表示放弃本次攻击,非法答复单独报告错误
		[[nodiscard]] auto replay_attack(state::reference_slot_type attacker, PendingAttack& attack) const noexcept -> execution::Task<result_type<bool>>;

		// 一次攻击的结算:战斗步骤 4 段(伤害步骤 5 段 + 伤害计算与破坏)
		auto resolve_battle(state::reference_slot_type attacker, std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>;
		// 伤害步骤 5 段(里侧翻面、伤害计算与破坏都在这一层)
		auto resolve_damage_steps(state::reference_slot_type attacker, std::optional<state::reference_slot_type> target) noexcept -> execution::Task<result_type<>>;

		// 伤害计算:结算战斗伤害并确定战破的怪兽
		// - 攻击力低:攻击方受差值伤害(守备表示同样适用)
		// - 守备表示被战破:不产生战斗伤害(无贯穿伤害)
		// - 0伤害不产生事件
		[[nodiscard]] auto apply_battle_damage(
			state::reference_slot_type attacker,
			std::optional<state::reference_slot_type> target,
			execution::EventWindowList& windows
		) noexcept -> std::vector<state::CardRelation>;
		// 破坏与送墓(计算后窗口之后执行:计算后时点怪兽仍在场上)
		auto apply_battle_destruction(std::span<const state::CardRelation> destroyed, execution::EventWindowList& windows) noexcept -> void;

		// ================================================================
		// ---- 时点与 SEGOC ----
		// ================================================================

		// 按已排序的连续分组询问驱动,选中项按玩家指定的顺序移入结果
		[[nodiscard]] auto decide_trigger_order(execution::TriggeredEffectList triggered) const noexcept -> execution::Task<std::optional<execution::TriggeredEffectList>>;
		// 打开一个时点并处理到底:收集 → SEGOC → 建链 → 响应窗口 → 结算 → 下一轮
		auto open_timing(std::span<const execution::EventWindow> windows, FreeChain free_chain = FreeChain::AFTER_CHAIN) noexcept -> execution::Task<result_type<>>;

		// ================================================================
		// ---- 胜负 ----
		// ================================================================

		// LP归零判定(有结果时由调用方提前返回)
		auto settle_life_points() noexcept -> bool;
		// 败方集合为空时返回false,否则记录胜方或平局并返回true
		auto settle_losses(utility::EnumMask<domain::Player> losers, domain::WinReason reason) noexcept -> bool;

		// ================================================================
		// ---- 目录辅助 ----
		// ================================================================

		// 把判定结果回填到条目
		static auto record_check(CatalogEntry& entry, const result_type<>& check) noexcept -> void;
		// 卡片 -> handle(未登记视为内部错误)
		[[nodiscard]] auto catalog_handle_of(state::reference_slot_type card) const noexcept -> std::optional<Handle>;

		// 当前持有优先权的玩家(空 = 不在窗口里)
		[[nodiscard]] auto priority_holder() const noexcept -> std::optional<domain::Player>;

		// ================================================================
		// ---- 目录:每个动作一段展开 ----
		// ================================================================

		[[nodiscard]] auto expand_advance_phase() const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_normal_summon(domain::NormalSummonType type) const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_declare_attack() const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_activate() const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_set_spell_trap() const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_change_position() const noexcept -> CatalogEntries;
		[[nodiscard]] auto expand_flip_summon() const noexcept -> CatalogEntries;

		// ================================================================
		// ---- 可暂停的主动动作 ----
		// ================================================================

		auto initialize_task() noexcept -> execution::Task<result_type<>>;
		auto advance_phase_task(std::optional<domain::Phase> destination = std::nullopt) noexcept -> execution::Task<result_type<>>;
		auto change_position_task(state::reference_slot_type card, domain::Position position) noexcept -> execution::Task<result_type<>>;
		auto flip_summon_task(state::reference_slot_type card) noexcept -> execution::Task<result_type<>>;
		auto activate_task(state::reference_slot_type source, dsl::EffectRef effect) noexcept -> execution::Task<result_type<>>;
		auto set_spell_trap_task(state::reference_slot_type card, domain::Placement placement) noexcept -> execution::Task<result_type<>>;

		// ================================================================
		// ---- 构造与生命周期 ----
		// ================================================================

	public:
		Duel(content::CardSet cards, execution::DecisionDriver decisions, DuelConfig config);

		Duel(const Duel&) = delete;
		auto operator=(const Duel&) -> Duel& = delete;
		Duel(Duel&&) = delete;
		auto operator=(Duel&&) -> Duel& = delete;

		~Duel() noexcept = default;

		// ================================================================
		// ---- 初始化 ----
		// ================================================================

		// 双方卡组入区并洗切、各抽初始手牌、设置生命值、确定先手与首个阶段
		auto initialize() noexcept -> result_type<>;

		[[nodiscard]] auto initialized() const noexcept -> bool;

		// ================================================================
		// ---- 查询 ----
		// ================================================================

		[[nodiscard]] auto state() const noexcept -> const state::State&;
		[[nodiscard]] auto handles() const noexcept -> const HandleTable&;
		[[nodiscard]] auto turn() const noexcept -> const Turn&;
		// 胜负(进行中为空)
		[[nodiscard]] auto outcome() const noexcept -> const std::optional<Outcome>&;
		// 权威端差分检查(含局内句柄和投影指纹)
		[[nodiscard]] auto projection() const noexcept -> Projection;
		// 全量状态指纹:状态层 + 流程层(回合/阶段/战斗步骤/连锁/优先权/进行中攻击/胜负)
		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
		// 正在构筑的连锁(窗口外为空,引用只在本次响应期间有效)
		[[nodiscard]] auto chain() const noexcept -> const execution::Chain&;

		// 效果的咒文速度(依据卡类型/子类型与发动方式)
		[[nodiscard]] auto effect_speed(state::reference_slot_type source, dsl::EffectRef effect) const noexcept -> domain::EffectSpeed;

		// 回合玩家的剩余通召权与召唤手续
		[[nodiscard]] auto normal_summon_remaining() const noexcept -> bool;
		[[nodiscard]] auto normal_summon_rules() const noexcept -> execution::NormalSummonRules;

		// 这张卡当前可用的通常召唤要求
		// - 基线按"原本等级"算(手牌里的怪兽等同里侧,不受静态效果影响)
		// - 再叠加该卡脚本里 normal_summon_permission 效果给出的要求(条件成立才生效)
		[[nodiscard]] auto normal_summon_requirements(state::reference_slot_type card) const noexcept -> execution::NormalSummonRequirementList;

		// ================================================================
		// ---- 判定(只读) ----
		// ================================================================

		// 能否推进阶段
		[[nodiscard]] auto can_advance_phase(std::optional<domain::Phase> destination = std::nullopt) const noexcept -> result_type<>;

		// 能否通常召唤:主阶段、召唤权、手牌、怪兽、落点空,且存在"不需要祭品"的召唤形式
		[[nodiscard]] auto can_normal_summon(state::reference_slot_type card, domain::FieldColumn column) const noexcept -> result_type<>;

		// 能否上级召唤:存在与祭品数量/来源匹配的召唤形式,且祭品不重复
		[[nodiscard]] auto can_tribute_summon(state::reference_slot_type card, domain::FieldColumn column, std::span<const state::reference_slot_type> tributes) const noexcept -> result_type<>;

		// 能否宣言直接攻击:战斗阶段、自己场上的表侧攻击怪兽、本回合未攻击过;
		// 对方空场,或该怪兽有"可以直接攻击"的效果
		[[nodiscard]] auto can_declare_direct_attack(state::reference_slot_type attacker) const noexcept -> result_type<>;

		// 能否宣言攻击某只怪兽:可攻击;目标必须是对方的怪兽
		[[nodiscard]] auto can_declare_attack(state::reference_slot_type attacker, state::reference_slot_type target) const noexcept -> result_type<>;

		// 能否变更表示形式:主阶段、自己的表侧怪兽、本回合未召唤/反转召唤/变更过、未攻击过
		[[nodiscard]] auto can_change_position(state::reference_slot_type card, domain::Position position) const noexcept -> result_type<>;

		// 能否反转召唤:主阶段、自己的里侧守备怪兽、不是本回合盖放的
		[[nodiscard]] auto can_flip_summon(state::reference_slot_type card) const noexcept -> result_type<>;

	private:
		// 在发动前的场面上判定,指定时点的效果将匹配事件留在本次执行帧
		[[nodiscard]] auto check_activation(execution::Context& context, dsl::EffectRef effect) const noexcept -> result_type<domain::EffectSpeed>;

	public:
		// 能否发动效果
		// - 来源:自己场上四区,或手牌里的魔法卡
		// - 优先权:窗口内由 priority_holder() 决定,否则是回合玩家
		// - 速度:响应窗口内首环也必须 >= 2 速,后续不得低于上一环
		// - 阶段:窗口外只允许主要阶段,手牌魔法只能在自己回合发动
		// - 盖放当回合:速攻魔法和陷阱通常不能发动
		[[nodiscard]] auto can_activate(state::reference_slot_type source, dsl::EffectRef effect) const noexcept -> result_type<>;

		// 能否盖放魔法/陷阱:主阶段、自己手牌、魔法或陷阱、落点可用(魔陷列/场地魔法区)
		[[nodiscard]] auto can_set_spell_trap(state::reference_slot_type card, domain::Placement placement) const noexcept -> result_type<>;

		// ================================================================
		// ---- 动作(先判后做;失败不留副作用) ----
		// ================================================================

		// 请求退出当前阶段,对方发动时处理完仍在原阶段,调用方按当前阶段重新选择动作
		auto advance_phase(std::optional<domain::Phase> destination = std::nullopt) noexcept -> result_type<>;
		// 通常召唤(表侧攻击)/盖放(里侧守备);两者共用每回合一次召唤权
		auto normal_summon(state::reference_slot_type card, domain::FieldColumn column, bool setting) noexcept -> result_type<>;
		// 上级召唤:先解放祭品,再上级召唤(与通常召唤共用每回合一次)
		auto tribute_summon(state::reference_slot_type card, domain::FieldColumn column, bool setting, std::span<const state::reference_slot_type> tributes) noexcept -> result_type<>;
		// 变更表示形式(表侧攻守互换)
		auto change_position(state::reference_slot_type card, domain::Position position) noexcept -> result_type<>;
		// 反转召唤:里侧守备 → 表侧攻击(不消耗通常召唤权)
		auto flip_summon(state::reference_slot_type card) noexcept -> result_type<>;
		// 直接攻击(对方空场,或有"可以直接攻击"的效果)
		auto declare_direct_attack(state::reference_slot_type attacker) noexcept -> result_type<>;
		// 攻击某只怪兽
		auto declare_attack(state::reference_slot_type attacker, state::reference_slot_type target) noexcept -> result_type<>;
		auto activate(state::reference_slot_type source, dsl::EffectRef effect) noexcept -> result_type<>;
		// 盖放魔法/陷阱(里侧)
		auto set_spell_trap(state::reference_slot_type card, domain::Placement placement) noexcept -> result_type<>;

		// ================================================================
		// ---- 合法动作目录(操作端用) ----
		// - 引擎不替你枚举:这里把 can_* 的判定组织成"按需展开"的候选表
		// - 先给种类,再展开具体候选;不预计算整棵树
		// ================================================================

		// 当前窗口值得展开的动作种类(按初始化和阶段粗筛)
		[[nodiscard]] auto catalog() const noexcept -> std::vector<CatalogAction>;

		// 展开某一类的全部候选(每条都带可用性与拒绝理由)
		[[nodiscard]] auto expand(CatalogAction action) const noexcept -> CatalogEntries;

		// ================================================================
		// ---- 快照 ----
		// ================================================================

		// 获取快照
		[[nodiscard]] auto snapshot() const noexcept -> Snapshot;

		// 就地恢复(Duel/State/HandleTable/Turn都是同一对象,内容被重置并重填)
		auto restore(const Snapshot& snapshot) noexcept -> result_type<>;
	};
}
