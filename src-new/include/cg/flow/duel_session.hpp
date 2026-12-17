#pragma once

#include <optional>
#include <variant>
#include <vector>

#include <cg/flow/duel.hpp>
#include <cg/flow/catalog.hpp>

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

			std::vector<Choice> candidates;
			Handle attacker;
		};

		// execution::CardSelectionDecision
		class CardSelectionDecision
		{
		public:
			std::vector<Handle> candidates;
			std::size_t min;
			std::size_t max;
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

	// 由调用方串行驱动
	// 首批从空闲快照接手攻击宣言,析构即永久关闭
	class DuelSession
	{
	public:
		enum class Status : std::uint8_t
		{
			IDLE,
			WAITING,
			FINISHED,
		};

	private:
		DecisionId id_;
		execution::DecisionWait wait_;
		Duel duel_;
		// 最后构造,关闭时先释放所有借用对局和等待点的帧。
		std::optional<execution::Task<result_type<>>> action_;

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
		[[nodiscard]] auto restore(const Snapshot& snapshot) noexcept -> result_type<>;
		[[nodiscard]] auto catalog() const -> result_type<std::vector<CatalogAction>>;
		[[nodiscard]] auto expand(CatalogAction action) const -> result_type<std::vector<CatalogEntry>>;

		[[nodiscard]] auto initialize() noexcept -> result_type<Status>;
		[[nodiscard]] auto start(CatalogActionPayload action) noexcept -> result_type<Status>;
		[[nodiscard]] auto start(DeclareAttackAction action) noexcept -> result_type<Status>;
		[[nodiscard]] auto pending() const -> std::optional<DecisionRequest>;
		// 取出自上次读取以来执行产生的展示信息
		[[nodiscard]] auto take_disclosures() noexcept -> execution::DisclosureList;
		// 有序候选下标,空列表可用于放过响应,卷回放弃必须明确选中放弃项
		[[nodiscard]] auto reply(domain::Player player, DecisionId id, std::vector<std::size_t> indices) noexcept -> result_type<Status>;
	};
}
