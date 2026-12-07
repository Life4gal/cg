#pragma once

#include <map>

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

	class State
	{
	public:
		using instances_type = std::map<CardInstanceId, CardInstance>;
		using size_type = instances_type::size_type;

		class QueryData
		{
			friend Query;

		public:
			std::reference_wrapper<const domain::TurnId> turn_id;
			std::reference_wrapper<const Field> field;
			std::reference_wrapper<const HiddenData> hidden_data;

		private:
			explicit QueryData(const State& state) noexcept;
		};

		class ModifyData
		{
			friend Modify;

		public:
			std::reference_wrapper<domain::TurnId> turn_id;
			std::reference_wrapper<Field> field;
			std::reference_wrapper<HiddenData> hidden_data;

		private:
			explicit ModifyData(State& state) noexcept;
		};

	private:
		// 所有卡牌实例
		instances_type instances_;
		// 下一个实例的id
		CardInstanceId::value_type next_instance_id_;

		// 所属玩家(视角)
		// null-opt: 服务端
		std::optional<domain::Player> viewer_;
		// 当前回合ID
		domain::TurnId turn_id_;

		// 游戏场地
		Field field_;
		// 隐藏数据
		HiddenData hidden_data_;

		[[nodiscard]] auto generate_instance_id() noexcept -> CardInstanceId;

	public:
		explicit State(std::optional<domain::Player> viewer = std::nullopt) noexcept;

		State(const State&) noexcept = delete;
		auto operator=(const State&) noexcept -> State& = delete;
		State(State&&) noexcept = delete;
		auto operator=(State&&) noexcept -> State& = delete;

		~State() noexcept = default;

		// ================================================================
		// 卡牌实例
		// ================================================================

		// 创建一张卡
		// identity为空表示该视角下不可知
		[[nodiscard]] auto create_card(domain::Player owner, const dsl::CardIdentity* identity = nullptr) noexcept -> CardInstance&;

		[[nodiscard]] auto find_instance(CardInstanceId card) noexcept -> CardInstance*;
		[[nodiscard]] auto find_instance(CardInstanceId card) const noexcept -> const CardInstance*;

		[[nodiscard]] auto viewer() const noexcept -> std::optional<domain::Player>;
	};
}
