#pragma once

#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <cg/flow/duel.hpp>
#include <cg/flow/catalog.hpp>
#include <cg/flow/player_view.hpp>

namespace cg::flow
{
	// 由驱动为每局分配唯一标识
	// 序号在局内跨动作递增
	class DecisionId
	{
	public:
		std::uint64_t session;
		std::uint64_t sequence;

		[[nodiscard]] auto operator==(const DecisionId&) const noexcept -> bool = default;
	};

	// 权威端自有数据
	// Handle是局内实例标识,发送给玩家前仍需转换视角
	class DecisionRequest
	{
	public:
		// execution::TriggerOrderDecision
		class TriggerOrderDecision
		{
		public:
			// execution::TriggerChoice
			class Choice
			{
			public:
				// execution::EffectSource
				Handle source;
				dsl::EffectRef::index_type index;
				// execution::EventWindow
				dsl::TriggerSource event;
				execution::EventWindow::size_type chain_link;
				// execution::EventWindow.EventPayload
				std::vector<Handle> cards;
				std::optional<domain::Player> player;
				std::optional<execution::EventPayload::value_type> amount;
			};

			std::vector<Choice> candidates;
			bool optional;
		};

		// execution::ChainResponseDecision
		class ChainResponseDecision
		{
		public:
			// execution::ChainResponseChoice
			class Choice
			{
			public:
				Handle source;
				dsl::EffectRef effect;
				domain::EffectSpeed speed;
			};

			execution::ChainResponseDecision::size_type length;
			domain::EffectSpeed speed;
			std::vector<Choice> candidates;
		};

		// execution::AttackReplayDecision
		class AttackReplayDecision
		{
		public:
			// execution::AttackReplayChoice
			class Choice : public std::variant<execution::CancelAttack, execution::DirectAttack, Handle>
			{
			public:
				using variant::variant;
			};

			Handle attacker;
			std::vector<Choice> candidates;
		};

		// execution::CardSelectionDecision
		class CardSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<Handle> candidates;
		};

		// execution::MonsterLocationDecision
		class MonsterLocationDecision
		{
		public:
			Handle card;
			std::vector<domain::MonsterLocation> candidates;
		};

		// execution::MonsterPositionDecision
		class MonsterPositionDecision
		{
		public:
			Handle card;
			std::vector<domain::Position> candidates;
		};

		// execution::Decision
		class Payload : public std::variant<
					TriggerOrderDecision,
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
					MonsterLocationDecision,
					MonsterPositionDecision
				>
		{
		public:
			using variant::variant;
		};

		DecisionId id;

		domain::Player player;
		Payload payload;
	};

	// 对应同一等待点的PlayerView,身份按该视图读取
	class CardLocation
	{
	public:
		// 共享额外怪兽区为空
		std::optional<domain::Player> player;
		// 区域
		domain::Zone zone;
		// 场上格位使用列,场地魔法区为空
		std::optional<domain::FieldColumn> column;
		// 己方手牌或墓地使用PlayerView::Zone::cards的下标
		std::optional<std::size_t> index;

		[[nodiscard]] constexpr auto operator==(const CardLocation&) const noexcept -> bool = default;
	};

	// 仅供当前应答玩家使用,候选下标交给reply_view
	class PlayerDecisionView
	{
	public:
		class ChainResponseDecision
		{
		public:
			class Choice
			{
			public:
				CardLocation source;
				// 应答玩家可发动的效果,包括己方盖卡
				dsl::EffectRef effect;
				domain::EffectSpeed speed;
			};

			execution::ChainResponseDecision::size_type length;
			domain::EffectSpeed speed;
			std::vector<Choice> candidates;
		};

		class AttackReplayDecision
		{
		public:
			class Choice : public std::variant<execution::CancelAttack, execution::DirectAttack, CardLocation>
			{
			public:
				using variant::variant;
			};

			CardLocation attacker;
			std::vector<Choice> candidates;
		};

		class CardSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<CardLocation> candidates;
		};

		// 己方牌组检索,卡密可重复,下标仅在当前请求内有效
		class DeckSelectionDecision
		{
		public:
			std::size_t min;
			std::size_t max;
			std::vector<domain::CardCode> candidates;
		};

		class MonsterLocationDecision
		{
		public:
			CardLocation card;
			std::vector<domain::MonsterLocation> candidates;
		};

		class MonsterPositionDecision
		{
		public:
			CardLocation card;
			std::vector<domain::Position> candidates;
		};

		class Payload : public std::variant<
					ChainResponseDecision,
					AttackReplayDecision,
					CardSelectionDecision,
					DeckSelectionDecision,
					MonsterLocationDecision,
					MonsterPositionDecision
				>
		{
		public:
			using variant::variant;
		};

		DecisionId id;

		domain::Player player;
		Payload payload;
	};

	// 主动操作按局和空闲轮次定位,下标仅在该类别的可用候选中有效
	class CatalogId
	{
	public:
		std::uint64_t session;
		std::uint64_t revision;
		CatalogAction action;

		[[nodiscard]] constexpr auto operator==(const CatalogId&) const noexcept -> bool = default;
	};

	class PlayerActionView
	{
	public:
		class AdvancePhase
		{
		public:
			[[nodiscard]] constexpr auto operator==(const AdvancePhase&) const noexcept -> bool = default;
		};

		// 通常召唤与盖放共用参数,由id.action区分
		class Summon
		{
		public:
			CardLocation card;
			domain::FieldColumn column;
			std::vector<CardLocation> tributes;

			[[nodiscard]] constexpr auto operator==(const Summon&) const noexcept -> bool = default;
		};

		class FlipSummon
		{
		public:
			CardLocation card;

			[[nodiscard]] constexpr auto operator==(const FlipSummon&) const noexcept -> bool = default;
		};

		class ChangePosition
		{
		public:
			CardLocation card;
			domain::Position position;

			[[nodiscard]] constexpr auto operator==(const ChangePosition&) const noexcept -> bool = default;
		};

		class DeclareAttack
		{
		public:
			CardLocation attacker;
			// 空表示直接攻击
			std::optional<CardLocation> target;

			[[nodiscard]] constexpr auto operator==(const DeclareAttack&) const noexcept -> bool = default;
		};

		class Activate
		{
		public:
			CardLocation card;
			dsl::EffectRef effect;

			[[nodiscard]] constexpr auto operator==(const Activate&) const noexcept -> bool = default;
		};

		class SetSpellTrap
		{
		public:
			CardLocation card;
			domain::Placement placement;

			[[nodiscard]] constexpr auto operator==(const SetSpellTrap&) const noexcept -> bool = default;
		};

		class Candidate : public std::variant<
					AdvancePhase,
					Summon,
					FlipSummon,
					ChangePosition,
					DeclareAttack,
					Activate,
					SetSpellTrap
				>
		{
		public:
			using variant::variant;
		};

		CatalogId id;

		domain::Player player;
		std::vector<Candidate> candidates;

		[[nodiscard]] constexpr auto operator==(const PlayerActionView&) const noexcept -> bool = default;
	};

	// 由调用方串行驱动
	// 从初始化或空闲快照开始,析构即永久关闭
	class DuelSession
	{
		friend class MatchDriver;
		friend class MatchReplay;
		friend class MatchRecord;

	public:
		enum class Status : std::uint8_t
		{
			IDLE,
			WAITING,
			FINISHED,
		};

	private:
		DecisionId id_;
		std::uint64_t catalog_revision_;
		execution::DecisionWait wait_;
		Duel duel_;
		// 最后构造,关闭时先释放所有借用对局和等待点的帧
		std::optional<execution::Task<result_type<>>> action_;

		[[nodiscard]] auto current_status() const noexcept -> std::optional<Status>;
		[[nodiscard]] auto random_hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto order_hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto resolve_action(domain::Player player, const CatalogId& id, std::size_t index) const -> result_type<CatalogActionPayload>;
		[[nodiscard]] auto resolve_reply(domain::Player player, DecisionId id, std::vector<std::size_t>& indices) const noexcept -> result_type<>;
		[[nodiscard]] auto progress() noexcept -> result_type<Status>;
		[[nodiscard]] auto execute(CatalogActionPayload action) noexcept -> execution::Task<result_type<>>;

	public:
		DuelSession(std::uint64_t session, content::CardSet cards, DuelConfig config);

		DuelSession(const DuelSession&) noexcept = delete;
		auto operator=(const DuelSession&) noexcept -> DuelSession& = delete;
		DuelSession(DuelSession&&) noexcept = delete;
		auto operator=(DuelSession&&) noexcept -> DuelSession& = delete;

		~DuelSession() noexcept = default;

		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
		[[nodiscard]] auto snapshot() const noexcept -> std::optional<Snapshot>;
		// 恢复成功后丢弃未取出的展示,调用方同时重置双方构建器并清理旧状态线的待发数据
		[[nodiscard]] auto restore(const Snapshot& snapshot) noexcept -> result_type<>;
		[[nodiscard]] auto catalog() const -> result_type<std::vector<CatalogAction>>;
		[[nodiscard]] auto expand(CatalogAction action) const -> result_type<std::vector<CatalogEntry>>;
		// 仅向当前行动者提供可用候选,无候选时返回空,等待期间拒绝查询
		[[nodiscard]] auto expand_view(const PlayerViewBuilder& builder, CatalogAction action) const -> result_type<std::optional<PlayerActionView>>;

		[[nodiscard]] auto initialize() noexcept -> result_type<Status>;
		[[nodiscard]] auto start(CatalogActionPayload action) noexcept -> result_type<Status>;
		[[nodiscard]] auto start(DeclareAttackAction action) noexcept -> result_type<Status>;
		// 由服务端传入已绑定的玩家,按当前轮次重新展开并提交所选动作
		[[nodiscard]] auto start_view(domain::Player player, CatalogId id, std::size_t index) -> result_type<Status>;
		[[nodiscard]] auto pending() const -> std::optional<DecisionRequest>;
		// 空闲或他人应答时返回空,无法完整定位候选时返回UNSUPPORTED_DECISION_VIEW
		[[nodiscard]] auto pending_view(const PlayerViewBuilder& builder) const -> result_type<std::optional<PlayerDecisionView>>;
		// 取出自上次读取以来执行产生的展示信息,同一批记录供双方视图复用
		[[nodiscard]] auto take_disclosures() noexcept -> execution::DisclosureList;
		// 初始化后每次推进返回时分别更新双方构建器,包括等待决策和对局结束时
		// 仅读取会话,按构建器的视角过滤传入的展示并更新其身份记忆
		[[nodiscard]] auto player_view(PlayerViewBuilder& builder, std::span<const execution::Disclosure> disclosures = {}) const noexcept -> result_type<PlayerView>;
		// pending()的权威候选下标,空列表可用于放过响应,卷回放弃必须明确选中放弃项
		[[nodiscard]] auto reply(domain::Player player, DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>;
		// pending_view()的玩家候选下标,牌组检索按本次请求的展示顺序转换
		[[nodiscard]] auto reply_view(domain::Player player, DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>;
	};
}
