#pragma once

#include <optional>
#include <span>
#include <vector>

#include <cg/flow/duel.hpp>
#include <cg/flow/catalog.hpp>
#include <cg/flow/decision_request.hpp>
#include <cg/flow/player_options.hpp>
#include <cg/flow/player_view.hpp>

namespace cg::flow
{
	class MatchRecord;

	// 由调用方串行驱动
	// 从初始化或空闲快照开始,析构即永久关闭
	class DuelSession
	{
		friend class MatchRecord;

	public:
		enum class Status : std::uint8_t
		{
			IDLE,
			WAITING,
			FINISHED,
		};

		// 输入被接受后的实际停点,执行中途失败时仍需同步局面
		class Progress
		{
		public:
			Status status;
			std::optional<Rejection> execution_error;
		};

		using session_type = DecisionId::session_type;
		using revision_type = CatalogId::revision_type;
		// unexpected表示入口拒绝,调用方可继续使用原操作机会
		using progress_result_type = result_type<Progress>;

	private:
		DecisionId id_;
		revision_type catalog_revision_;
		execution::DecisionWait wait_;
		Duel duel_;
		MatchRecord* record_;
		// 最后构造,关闭时先释放所有借用对局和等待点的帧
		std::optional<execution::Task<result_type<>>> action_;

		[[nodiscard]] auto random_hash() const noexcept -> std::uint64_t;
		// 规则指纹按卡密汇总列表区域,重放还需区分同名实例和候选顺序
		[[nodiscard]] auto order_hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto resolve_action(domain::Player player, const CatalogId& id, std::size_t index) const noexcept -> result_type<CatalogActionPayload>;
		// 将玩家下标映射为权威下标,使用本次问题的候选顺序
		[[nodiscard]] auto resolve_reply(domain::Player player, DecisionId id, std::vector<std::size_t>& indices) const noexcept -> result_type<>;
		[[nodiscard]] auto progress() noexcept -> Progress;
		[[nodiscard]] auto execute(CatalogActionPayload action) noexcept -> execution::Task<result_type<>>;
		[[nodiscard]] auto start_resolved(CatalogActionPayload action) noexcept -> Progress;

	public:
		DuelSession(session_type session, content::CardSet cards, DuelConfig config) noexcept;
		// 重建本局记录,调用方独占记录并保证其生命周期覆盖会话
		DuelSession(session_type session, const content::CardSet& cards, const DuelConfig& config, MatchRecord& record) noexcept;

		DuelSession(const DuelSession&) noexcept = delete;
		auto operator=(const DuelSession&) noexcept -> DuelSession& = delete;
		DuelSession(DuelSession&&) noexcept = delete;
		auto operator=(DuelSession&&) noexcept -> DuelSession& = delete;

		~DuelSession() noexcept = default;

		// 初始化或首次恢复成功前为空
		[[nodiscard]] auto current_status() const noexcept -> std::optional<Status>;
		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto snapshot() const noexcept -> std::optional<Snapshot>;
		// 恢复成功后丢弃未取出的展示,调用方同时重置双方构建器并清理旧状态线的待发数据
		[[nodiscard]] auto restore(const Snapshot& snapshot) noexcept -> result_type<>;
		[[nodiscard]] auto catalog() const noexcept -> result_type<std::vector<CatalogAction>>;
		[[nodiscard]] auto expand(CatalogAction action) const noexcept -> result_type<std::vector<CatalogEntry>>;
		// 仅向当前行动者提供可用候选,无候选时返回空,等待期间拒绝查询
		[[nodiscard]] auto expand_view(const PlayerViewBuilder& builder, CatalogAction action) const noexcept -> result_type<std::optional<PlayerActionView>>;

		[[nodiscard]] auto initialize() noexcept -> progress_result_type;
		[[nodiscard]] auto start(CatalogActionPayload action) noexcept -> progress_result_type;
		[[nodiscard]] auto start(DeclareAttackAction action) noexcept -> progress_result_type;
		// 由服务端传入已绑定的玩家,按当前轮次重新展开并提交所选动作
		[[nodiscard]] auto start_view(domain::Player player, const CatalogId& id, std::size_t index) noexcept -> progress_result_type;
		[[nodiscard]] auto pending() const noexcept -> std::optional<DecisionRequest>;
		// 空闲或他人应答时返回空,无法完整定位候选时返回UNSUPPORTED_DECISION_VIEW
		[[nodiscard]] auto pending_view(const PlayerViewBuilder& builder) const noexcept -> result_type<std::optional<PlayerDecisionView>>;
		// 取出自上次读取以来执行产生的展示信息,同一批记录供双方视图复用
		[[nodiscard]] auto take_disclosures() noexcept -> execution::DisclosureList;
		// 初始化后每次推进返回时分别更新双方构建器,包括等待决策和对局结束时
		// 仅读取会话,按构建器的视角过滤传入的展示并更新其身份记忆
		[[nodiscard]] auto player_view(PlayerViewBuilder& builder, std::span<const execution::Disclosure> disclosures = {}) const noexcept -> result_type<PlayerView>;
		// pending()的权威候选下标,空列表可用于放过响应,卷回放弃必须明确选中放弃项
		[[nodiscard]] auto reply(domain::Player player, DecisionId id, std::vector<std::size_t> indices) noexcept -> progress_result_type;
		// pending_view()的玩家候选下标,牌组检索按本次请求的展示顺序转换
		[[nodiscard]] auto reply_view(domain::Player player, DecisionId id, std::vector<std::size_t> indices) noexcept -> progress_result_type;
	};
}
