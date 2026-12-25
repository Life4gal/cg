#pragma once

#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <cg/service/player_message.hpp>

namespace cg::client
{
	// 本席对可选响应的处理方式,由宿主在每次待答时传给should_pass
	enum class Timing : std::uint8_t
	{
		// 仅自动放过空链且没有时点提示的连锁响应
		AUTO,
		// 所有待答都交给玩家
		ON,
		// 自动放过连锁响应和选发诱发效果,必发排序、选卡、卷回等仍由玩家处理
		OFF,
	};

	// 通常召唤与怪兽盖放共用的本席草稿,所有位置均取自本轮PlayerView
	class NormalSummonDraft
	{
	public:
		// 表侧召唤或里侧盖放,是否需要解放由这张手牌的召唤要求决定
		domain::NormalSummonType type;
		// 要出场的手牌,同名卡按手牌位置区分
		flow::CardLocation card;
		// 已选祭品按点选顺序保存,便于逐张撤回
		// 实际解放由权威端执行
		flow::CardLocations tributes;
		// 已选的己方主怪兽区列,改选祭品时清除
		std::optional<domain::FieldColumn> column;

		// 可追加的祭品,选入后仍能满足至少一种召唤要求并取得落点
		flow::CardLocations candidates;
		// 仅用已选祭品就能出场的列,包括解放后腾出的列
		// 免祭品召唤与上级召唤都可行时,columns和candidates可以同时非空
		std::vector<domain::FieldColumn> columns;
	};

	// 单只主动特召的本席草稿,依次确定路线、手续输入、落点和表示形式
	// 改选前面的步骤时清除依赖该选择的后续结果
	class SpecialSummonDraft
	{
	public:
		// 要特殊召唤的本席卡片
		flow::CardLocation card;
		// 从本轮所有路线中筛出属于当前实例且存在完整解的路线
		flow::SpecialSummonRouteViewList routes;
		// routes中的本地下标,仅一条路线时自动选中
		// 确认时提交routes[*route].route中的脚本引用
		std::optional<std::size_t> route;
		// 当前路线已选的输入,同调时首项为调整,后续为非调整
		// 用途由手续定义,例如亚白龙要展示的白龙
		flow::CardLocations selected;
		// 仍能完成当前手续的下一张卡
		flow::CardLocations candidates;
		// 可用格包括素材将腾出的格,同列的主区与额外区分别选择
		std::vector<domain::AnyMonsterLocation> destinations;
		std::optional<domain::AnyMonsterLocation> destination;
		// 选列后按路线给出的可用表示形式
		std::vector<domain::Position> positions;
		// 已选表示形式,选定后即可确认整次特召
		std::optional<domain::Position> position;
	};

	// 当前没有召唤草稿,是否有主动权或正在提交由Session另行判断
	class EmptyDraft {};

	// 同一席位一次只编辑一种手续,确认后保留草稿以便被拒时继续编辑
	class Draft : public std::variant<EmptyDraft, NormalSummonDraft, SpecialSummonDraft>
	{
	public:
		using variant::variant;
	};

	// choose和confirm生成的完整主动请求,由宿主发送并将结果交回Session::resolve
	class ActionRequest
	{
	public:
		using request_id_type = std::uint64_t;

		// 本席Session分配的提交序号,同一轮被拒后重试也会取得新序号
		request_id_type request;
		// 权威端给出的局号和空闲轮次,同轮重试沿用此标识
		flow::ActionId id;
		// 已选齐参数的动作,其中的卡片位置均按id对应的视图解释
		flow::PlayerAction action;
	};

	// 每局每席一个操作会话,由宿主按序交付本席更新与提交结果
	// 召唤的选卡、撤销和取消只修改本地草稿,正式待答由宿主按pending中的问题编号另行答复
	// 查询返回的指针、引用和span借用本会话的数据,更新局面或修改选择后应重新获取
	class Session
	{
	public:
		using session_type = flow::ActionId::session_type;
		using request_id_type = ActionRequest::request_id_type;
		using cards_type = flow::CardLocations;

		// 宿主反馈的提交结果,动作执行后的局面由apply接收
		using result_type = std::expected<void, service::PlayerError>;

	private:
		session_type session_;
		domain::Player player_;
		std::optional<service::PlayerUpdate> current_;
		// 最近一次接受的本席主动轮次,失去主动权后仍保留,用于拒绝过期更新
		std::optional<flow::ActionId::revision_type> last_revision_;
		// 参数齐全的动作直接列出,两类召唤先列出可选手牌,选中后再按需计算后续候选
		std::vector<flow::PlayerAction> choices_;
		cards_type summonable_;
		cards_type special_summonable_;
		// 当前正式选材题的本地答复,换题、同步或页面刷新时重新锁定必选项
		std::vector<std::size_t> materials_;
		Draft draft_;
		request_id_type next_request_;
		// 当前等待结果的本地提交序号,同一时刻最多有一条主动请求在途
		std::optional<request_id_type> submitting_;

		auto refresh_actions() noexcept -> void;
		[[nodiscard]] auto submit(flow::PlayerAction action) noexcept -> ActionRequest;
		auto refresh_normal_summon_choices(NormalSummonDraft& draft) const noexcept -> void;
		auto refresh_special_summon_choices(SpecialSummonDraft& draft) const noexcept -> void;

	public:
		Session(session_type session, domain::Player player) noexcept;

		Session(const Session&) noexcept = delete;
		auto operator=(const Session&) noexcept -> Session& = delete;
		Session(Session&&) noexcept = delete;
		auto operator=(Session&&) noexcept -> Session& = delete;

		~Session() noexcept = default;

		// 增量更新与重连同步共用,同轮且操作事实一致时保留草稿和在途请求
		// 新轮次或失去主动权时清除两者,此后旧请求的结果失效
		[[nodiscard]] auto apply(service::PlayerUpdate update) noexcept -> bool;
		[[nodiscard]] auto current() const noexcept -> const std::optional<service::PlayerUpdate>&;
		// 仅返回本席可作答的正式问题,投影失败的原因由current()->pending保留
		[[nodiscard]] auto pending() const noexcept -> const flow::PlayerDecisionView*;
		[[nodiscard]] auto submitting() const noexcept -> bool;

		// 正式选材待答,与下方两类主动召唤草稿独立
		[[nodiscard]] auto synchro_material_question() const noexcept -> const flow::PlayerDecisionView::SynchroMaterialDecision*;
		[[nodiscard]] auto xyz_material_question() const noexcept -> const flow::PlayerDecisionView::XyzMaterialDecision*;
		[[nodiscard]] auto link_material_question() const noexcept -> const flow::PlayerDecisionView::LinkMaterialDecision*;
		auto reset_materials() noexcept -> void;
		[[nodiscard]] auto materials() const noexcept -> const std::vector<std::size_t>&;
		[[nodiscard]] auto material_choices() const noexcept -> std::vector<std::size_t>;
		[[nodiscard]] auto toggle_material(std::size_t index) noexcept -> bool;
		[[nodiscard]] auto materials_complete() const noexcept -> bool;

		// 是否应对当前正式待答自动提交空答复
		[[nodiscard]] auto should_pass(Timing timing) const noexcept -> bool;
		// 抽卡、准备或结束阶段只有推进选项时,建议宿主自动推进
		[[nodiscard]] auto should_advance() const noexcept -> bool;

		// 可直接提交的完整动作,选项下标仅在本地使用
		[[nodiscard]] auto choices() const noexcept -> std::span<const flow::PlayerAction>;
		// 按choices()中的下标生成请求,有草稿或在途请求时返回空
		[[nodiscard]] auto choose(std::size_t index) noexcept -> std::optional<ActionRequest>;

		// 可通常召唤或盖放的手牌,含无需祭品和解放后才有落点的情况
		[[nodiscard]] auto normal_summon_candidates() const noexcept -> const cards_type&;
		[[nodiscard]] auto normal_summon_draft() const noexcept -> const NormalSummonDraft*;
		[[nodiscard]] auto begin_normal_summon(const flow::CardLocation& card, domain::NormalSummonType type) noexcept -> bool;
		[[nodiscard]] auto toggle_tribute(const flow::CardLocation& card) noexcept -> bool;

		// 合并同一张卡的可行路线,手牌和额外卡组各自按本轮位置定位
		[[nodiscard]] auto special_summon_candidates() const noexcept -> const cards_type&;
		[[nodiscard]] auto special_summon_draft() const noexcept -> const SpecialSummonDraft*;
		[[nodiscard]] auto begin_special_summon(const flow::CardLocation& card) noexcept -> bool;
		// index对应当前草稿的routes,重新选择路线会清空已选输入
		[[nodiscard]] auto select_route(std::size_t index) noexcept -> bool;
		[[nodiscard]] auto toggle_input(const flow::CardLocation& card) noexcept -> bool;
		[[nodiscard]] auto select_destination(domain::AnyMonsterLocation slot) noexcept -> bool;
		[[nodiscard]] auto select_position(domain::Position position) noexcept -> bool;

		// 两类主动召唤共用的选区、撤销和提交
		// 选择主怪兽区列,选择共享格使用select_destination
		[[nodiscard]] auto select_column(domain::FieldColumn column) noexcept -> bool;
		// 逆序撤回一步,跳过自动选中的唯一路线,已无步骤可撤回时退出草稿
		[[nodiscard]] auto undo() noexcept -> bool;
		// 一次放弃整份草稿,保留当前轮次的操作机会
		[[nodiscard]] auto cancel() noexcept -> bool;

		// 手续完整时生成请求,choose和confirm生成请求后都冻结本席主动操作
		[[nodiscard]] auto confirm() noexcept -> std::optional<ActionRequest>;
		// 返回值表示结果是否匹配当前在途请求,拒绝后恢复编辑,接受后清空选项并等待新局面
		[[nodiscard]] auto resolve(request_id_type request, const result_type& result) noexcept -> bool;
	};
}
