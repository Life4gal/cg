#pragma once

#include <array>
#include <deque>
#include <vector>

#include <cg/domain/phase.hpp>
#include <cg/domain/player.hpp>

#include <cg/state/card.hpp>
#include <cg/state/field.hpp>

namespace cg::state
{
	class Query;
	class Modify;

	// 隐藏数据
	// 基于当前视角,未知数据的可知部分(即数量)
	class HiddenData
	{
	public:
		using size_type = Field::size_type;

		// 对手的卡组(未公开)数量
		size_type opponent_deck;
		// 对手的额外卡组(里侧)数量
		size_type opponent_extra_deck;
		// 对手的手牌(未公开)数量
		size_type opponent_hand;
		// 对手的除外区(里侧)数量
		size_type opponent_banished;
	};

	// 玩家级脚本状态
	class ScriptStatePerPlayer
	{
	public:
		using value_type = ScriptStatePerCard::value_type;

		dsl::StateKey key;
		dsl::StateLifetime lifetime;

		value_type value;
	};

	class ScriptStatePerPlayerList : public std::vector<ScriptStatePerPlayer>
	{
	public:
		using vector::vector;
	};

	// 持续修饰:效果在有限期内给某张卡附加的修饰(直到回合结束/离场…)
	class LingeringModifier
	{
	public:
		// TODO: 参数类型?
		using value_type = ScriptStatePerPlayer::value_type;

		// 效果施加者
		reference_slot_type source;
		// 效果目标
		reference_slot_type target;
		// 原语
		dsl::Primitive primitive;
		// 生命周期
		dsl::StateLifetime lifetime;
		// 参数
		std::vector<value_type> args;
	};

	class LingeringModifierList : public std::vector<LingeringModifier>
	{
	public:
		using vector::vector;
	};

	class State
	{
	public:
		using instances_type = std::deque<CardInstance>;
		using size_type = instances_type::size_type;
		using summon_limits_type = std::array<std::vector<domain::CardCode>, 2>;

		class QueryData
		{
			friend Query;

		public:
			std::reference_wrapper<const instances_type> instances;
			std::reference_wrapper<const domain::TurnId> turn_id;
			std::reference_wrapper<const Field> field;
			std::reference_wrapper<const HiddenData> hidden_data;
			std::reference_wrapper<const std::array<ScriptStatePerPlayerList, 2>> player_states;
			std::reference_wrapper<const LingeringModifierList> lingering_modifiers;
			std::reference_wrapper<const summon_limits_type> limited_special_summons;

		private:
			explicit QueryData(const State& state) noexcept;

		public:
			// 没有道理保存QueryData,删除这些功能可以一定程度缓解问题(增加出问题难度)
			QueryData(const QueryData&) noexcept = delete;
			auto operator=(const QueryData&) noexcept -> QueryData& = delete;
			QueryData(QueryData&&) noexcept = delete;
			auto operator=(QueryData&&) noexcept -> QueryData& = delete;

			~QueryData() noexcept = default;
		};

		class ModifyData
		{
			friend Modify;

		public:
			std::reference_wrapper<instances_type> instances;
			std::reference_wrapper<domain::TurnId> turn_id;
			std::reference_wrapper<Field> field;
			std::reference_wrapper<HiddenData> hidden_data;
			std::reference_wrapper<std::array<ScriptStatePerPlayerList, 2>> player_states;
			std::reference_wrapper<LingeringModifierList> lingering_modifiers;
			std::reference_wrapper<summon_limits_type> limited_special_summons;

		private:
			explicit ModifyData(State& state) noexcept;

		public:
			// 没有道理保存ModifyData,删除这些功能可以一定程度缓解问题(增加出问题难度)
			ModifyData(const ModifyData&) noexcept = delete;
			auto operator=(const ModifyData&) noexcept -> ModifyData& = delete;
			ModifyData(ModifyData&&) noexcept = delete;
			auto operator=(ModifyData&&) noexcept -> ModifyData& = delete;

			~ModifyData() noexcept = default;
		};

	private:
		// 所有卡牌实例(地址稳定;追加不失效)
		instances_type instances_;

		// 所属玩家(视角)
		// null-opt: 服务端
		std::optional<domain::Player> viewer_;
		// 当前回合ID
		domain::TurnId turn_id_;

		// 游戏场地
		Field field_;

		// 隐藏数据
		HiddenData hidden_data_;

		// 玩家级脚本状态
		std::array<ScriptStatePerPlayerList, 2> player_states_;

		// 持续修饰
		LingeringModifierList lingering_modifiers_;

		// 本回合按玩家和卡名登记的限次召唤手续,与效果使用次数分开
		summon_limits_type limited_special_summons_;

	public:
		explicit State(std::optional<domain::Player> viewer = std::nullopt) noexcept;

		State(const State&) noexcept = delete;
		auto operator=(const State&) noexcept -> State& = delete;
		State(State&&) noexcept = delete;
		auto operator=(State&&) noexcept -> State& = delete;

		~State() noexcept = default;

		// ================================================================
		// 重置
		// ================================================================

		// 清空全部实例/场地/隐藏数据,回合ID归零,旧实例的引用全部失效
		auto reset() noexcept -> void;

		// ================================================================
		// 卡牌实例
		// ================================================================

		// 创建一个卡牌实例
		// identity为空表示该视角下不可知
		// 创建一张卡;code 为空表示该视角下不可知
		[[nodiscard]] auto create_card(domain::Player owner, std::optional<domain::CardCode> code = std::nullopt) noexcept -> CardInstance&;

		// ================================================================
		// 所属玩家(视角)
		// ================================================================

		[[nodiscard]] auto viewer() const noexcept -> std::optional<domain::Player>;

		// ================================================================
		// 状态指纹
		// ================================================================

		// 全量状态指纹(调试/测试用):覆盖LP/回合/隐藏数据/每张实例的全部字段/区域成员
		// - 卡组按顺序参与;其余袋区按卡密排序后参与(顺序无关)
		[[nodiscard]] auto hash() const noexcept -> std::uint64_t;
	};
}
