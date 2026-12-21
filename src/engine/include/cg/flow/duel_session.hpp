#pragma once

#include <optional>
#include <vector>

#include <cg/flow/session_status.hpp>
#include <cg/flow/duel.hpp>
#include <cg/flow/catalog.hpp>
#include <cg/flow/decision_request.hpp>

namespace cg::flow
{
	class MatchRecord;

	// 由调用方串行驱动
	// 从初始化或空闲快照开始,析构即永久关闭
	class DuelSession
	{
		friend class MatchRecord;
		friend class MatchReplay;
		friend class PlayerSession;

	public:
		// 输入被接受后的实际停点,执行中途失败时仍需同步局面
		class Progress
		{
		public:
			SessionStatus status;
			std::optional<Rejection> execution_error;
		};

		using session_type = DecisionId::session_type;
		using revision_type = CatalogId::revision_type;
		using indices_type = execution::DecisionWait::indices_type;
		// unexpected表示入口拒绝,调用方可继续使用原操作机会
		using progress_result_type = result_type<Progress>;

	private:
		using action_task_type = execution::Task<result_type<>>;

		DecisionId id_;
		revision_type catalog_revision_;
		execution::DecisionWait wait_;
		Duel duel_;
		MatchRecord* record_;
		// 最后构造,关闭时先释放所有借用对局和等待点的帧
		std::optional<action_task_type> action_;

		[[nodiscard]] auto random_hash() const noexcept -> std::uint64_t;
		// 规则指纹按卡密汇总列表区域,重放还需区分同名实例和候选顺序
		[[nodiscard]] auto order_hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto progress() noexcept -> Progress;
		[[nodiscard]] auto prepare_summon(
			Handle card,
			domain::FieldColumn column,
			domain::NormalSummonType type,
			const handles_type& tributes
		) noexcept -> result_type<action_task_type>;
		[[nodiscard]] auto prepare(const CatalogActionPayload& action) noexcept -> result_type<action_task_type>;
		template<typename Action>
		[[nodiscard]] auto start_prepared(action_task_type task, Action&& action) noexcept -> progress_result_type;
		[[nodiscard]] auto start_mapped(CatalogActionPayload action) noexcept -> progress_result_type;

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
		[[nodiscard]] auto current_status() const noexcept -> std::optional<SessionStatus>;
		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto snapshot() const noexcept -> std::optional<Snapshot>;
		// 恢复成功后丢弃未取出的展示,调用方同时重置双方构建器并清理旧状态线的待发数据
		[[nodiscard]] auto restore(const Snapshot& snapshot) noexcept -> result_type<>;
		[[nodiscard]] auto catalog() const noexcept -> result_type<std::vector<CatalogAction>>;
		[[nodiscard]] auto expand(CatalogAction action) const noexcept -> result_type<CatalogEntries>;

		[[nodiscard]] auto initialize() noexcept -> progress_result_type;
		[[nodiscard]] auto start(CatalogActionPayload action) noexcept -> progress_result_type;
		[[nodiscard]] auto start(SpecialSummonAction action) noexcept -> progress_result_type;
		[[nodiscard]] auto start(DeclareAttackAction action) noexcept -> progress_result_type;
		[[nodiscard]] auto pending() const noexcept -> std::optional<DecisionRequest>;
		// 取出自上次读取以来执行产生的展示信息,同一批记录供双方视图复用
		[[nodiscard]] auto take_disclosures() noexcept -> execution::DisclosureList;
		// pending()的权威候选下标,空列表可用于放过响应,卷回放弃必须明确选中放弃项
		[[nodiscard]] auto reply(domain::Player player, DecisionId id, indices_type indices) noexcept -> progress_result_type;
	};
}
