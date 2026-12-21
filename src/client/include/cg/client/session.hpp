#pragma once

#include <expected>
#include <optional>
#include <span>
#include <vector>

#include <cg/service/player_message.hpp>

namespace cg::client
{
	enum class Timing : std::uint8_t
	{
		AUTO,
		ON,
		OFF,
	};

	// 草稿按选择顺序保留祭品,候选仅含可以完成手续的下一步
	class SummonDraft
	{
	public:
		domain::NormalSummonType type;
		flow::CardLocation card;
		std::vector<flow::CardLocation> tributes;
		std::optional<domain::FieldColumn> column;

		std::vector<flow::CardLocation> candidates;
		std::vector<domain::FieldColumn> columns;
	};

	class SummonRequest
	{
	public:
		using request_id_type = std::uint64_t;

		// 区分同一操作轮次被拒绝后的再次提交
		request_id_type request;
		flow::CatalogId catalog;
		flow::PlayerActionView::Summon summon;
	};

	// 每局每席一个会话,由宿主按序交付本席更新与提交结果
	class Session
	{
	public:
		using session_type = flow::CatalogId::session_type;
		using request_id_type = SummonRequest::request_id_type;
		using cards_type = std::vector<flow::CardLocation>;

		using result_type = std::expected<void, service::PlayerError>;

	private:
		session_type session_;
		domain::Player player_;
		std::optional<service::PlayerUpdate> current_;
		std::optional<flow::CatalogId::revision_type> last_revision_;
		cards_type summonable_;
		std::optional<SummonDraft> draft_;
		request_id_type next_request_{1};
		std::optional<request_id_type> submitting_;

		auto refresh_choices() noexcept -> void;

	public:
		Session(session_type session, domain::Player player) noexcept;

		Session(const Session&) noexcept = delete;
		auto operator=(const Session&) noexcept -> Session& = delete;
		Session(Session&&) noexcept = delete;
		auto operator=(Session&&) noexcept -> Session& = delete;

		~Session() noexcept = default;

		// 增量更新与重连同步共用,新轮次或失去行动权时清除草稿
		[[nodiscard]] auto apply(service::PlayerUpdate update) noexcept -> bool;
		[[nodiscard]] auto current() const noexcept -> const std::optional<service::PlayerUpdate>&;
		[[nodiscard]] auto pending() const noexcept -> const flow::PlayerDecisionView*;
		[[nodiscard]] auto submitting() const noexcept -> bool;

		// 在当前待答或目录收齐后判断,由调用方负责提交和投递
		[[nodiscard]] auto should_pass(Timing timing) const noexcept -> bool;
		[[nodiscard]] auto should_advance(std::span<const flow::PlayerActionView> available) const noexcept -> bool;

		// 通常召唤与盖放共用手牌、祭品与落点判定
		[[nodiscard]] auto summonable() const noexcept -> const cards_type&;
		[[nodiscard]] auto draft() const noexcept -> const std::optional<SummonDraft>&;
		[[nodiscard]] auto begin_summon(const flow::CardLocation& card, domain::NormalSummonType type) noexcept -> bool;
		[[nodiscard]] auto toggle_tribute(const flow::CardLocation& card) noexcept -> bool;
		[[nodiscard]] auto select_column(domain::FieldColumn column) noexcept -> bool;
		[[nodiscard]] auto undo() noexcept -> bool;
		[[nodiscard]] auto cancel() noexcept -> bool;

		// 确认后冻结输入,拒绝恢复编辑,接受后等待新局面
		[[nodiscard]] auto confirm() noexcept -> std::optional<SummonRequest>;
		[[nodiscard]] auto resolve(request_id_type request, const result_type& result) noexcept -> bool;
	};
}
