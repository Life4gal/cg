#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include <cg/flow/duel_session.hpp>

namespace cg::flow
{
	// 仅供权威端保存
	// 规则语义或决策编号发生不兼容变化时递增版本
	class MatchRecord
	{
		friend class DuelSession;
		friend class MatchReplay;

	public:
		// v7:记录主动特召的完整路线、输入组与落点,指纹包含本回合限次手续
		constexpr static std::uint32_t current_version = 7;

		class Initialize {};

		class Reply
		{
		public:
			domain::Player player;
			execution::Decision::Kind decision;
			DuelSession::indices_type indices;
		};

		// 显式恢复也属于时间线输入,快照单独分配以保持普通步骤紧凑
		using restore_type = std::shared_ptr<const Snapshot>;

		using input_type = std::variant<
			Initialize,
			CatalogActionPayload,
			SpecialSummonAction,
			Reply,
			restore_type
		>;

		class Check
		{
		public:
			SessionStatus status;
			std::optional<domain::RejectReason> error;
			std::uint64_t hash;
			std::uint64_t random_hash;
			std::uint64_t order_hash;
		};

		class Step
		{
		public:
			input_type input;
			Check check;
		};

		std::uint32_t version{current_version};
		content::CardSet::fingerprint_type fingerprint{};
		DuelConfig config;
		std::vector<Step> steps;

	private:
		[[nodiscard]] static auto capture(const DuelSession& session, const DuelSession::Progress& progress) noexcept -> Check;
	};

	class MatchReplay
	{
	public:
		enum class Mismatch : std::uint8_t
		{
			VERSION,
			CARD_SET,
			CHECKPOINT,
			INPUT,
			STATUS,
			EXECUTION_ERROR,
			STATE,
			RANDOM,
			ORDER,
		};

		class Failure
		{
		public:
			Mismatch reason;
			// 从0开始,头部不匹配时为空
			std::optional<std::size_t> step;
		};

		class Checkpoint
		{
		public:
			// 执行完该步的安全点
			std::size_t step;
			Snapshot snapshot;
		};

		// 由调用方提供新局号
		// 成功时交还可继续推进的权威会话
		[[nodiscard]] static auto run(
			DecisionId::session_type session,
			content::CardSet cards,
			const MatchRecord& record,
			const Checkpoint* checkpoint = nullptr
		) noexcept -> std::expected<std::unique_ptr<DuelSession>, Failure>;
	};
}
