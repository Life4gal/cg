#pragma once

#include <functional>
#include <optional>
#include <variant>

#include <cg/domain/summon.hpp>

#include <cg/dsl/special_summon_route.hpp>
#include <cg/dsl/statement.hpp>

#include <cg/state/card.hpp>

#include <cg/execution/frame.hpp>
#include <cg/execution/task.hpp>

namespace cg::flow
{
	// 一次手续的输入只在当前动作或连锁结算中存活
	// 主动提交已校验,效果后选择须在执行时复查
	class NormalSummonPlan
	{
	public:
		class Submission
		{
		public:
			domain::FieldColumn column;
			state::reference_slots_type tributes;
		};

		domain::Player player;
		state::reference_slot_type card;
		domain::Position position;
		bool consume_turn_limit;
		// 主动提交已确定祭品和列,追加召唤在实际执行时选择
		std::optional<Submission> submission;
	};

	class FlipSummonPlan
	{
	public:
		state::reference_slot_type card;
	};

	// 脚本给出的自身特召手续
	// 展示、丢弃等支付不会自动成为召唤素材
	class ScriptSpecialSummonPlan
	{
	public:
		state::reference_slot_type card;
		domain::AnyMonsterPlacement placement;
		domain::SummonMethod method;
		std::optional<dsl::SpecialSummonRoute> limit;
		std::reference_wrapper<const dsl::StatementList> cost;
		execution::Frame frame;
	};

	class SynchroSummonPlan
	{
	public:
		class Submission
		{
		public:
			state::reference_slot_type card;
			domain::AnyMonsterPlacement placement;
			state::reference_slots_type materials;
		};

		// 本环只选定目标,不跨清链保留候选列表、链环或解释器上下文
		class Choice
		{
		public:
			domain::Player player;
			state::CardRelation required;
			state::CardRelation target;
			dsl::SummonProcedureRef route;
		};

		using input_type = std::variant<Submission, Choice>;

		input_type input;
	};

	class XyzSummonPlan
	{
	public:
		class Submission
		{
		public:
			state::reference_slot_type card;
			domain::AnyMonsterPlacement placement;
			// 仅本次直接使用的素材,承接的附属实例由状态层转移
			state::reference_slots_type materials;
			// 仅需在成功时登记次数的路线有值,放置时尚未占用次数
			std::optional<dsl::SpecialSummonRoute> limit;
		};

		// 本环只选实例,不能在清链前冻结手续或依赖陷阱仍在场上
		class Choice
		{
		public:
			domain::Player player;
			state::CardRelation target;
		};

		using input_type = std::variant<Submission, Choice>;

		input_type input;
	};

	// 后续手续占位,灵摆可能同时放置多只
	class PendulumSummonPlan {};

	class LinkSummonPlan
	{
	public:
		class Submission
		{
		public:
			state::reference_slot_type card;
			domain::AnyMonsterPlacement placement;
			state::reference_slots_type materials;
		};

		class Choice
		{
		public:
			domain::Player player;
			state::CardRelation required;
			state::CardRelation target;
			dsl::SummonProcedureRef route;
		};

		using input_type = std::variant<Submission, Choice>;

		input_type input;
	};

	class SummonPlan : public std::variant<
				NormalSummonPlan,
				FlipSummonPlan,
				ScriptSpecialSummonPlan,
				SynchroSummonPlan,
				XyzSummonPlan,
				PendulumSummonPlan,
				LinkSummonPlan
			>
	{
	public:
		using variant::variant;
	};

	class SummonSkipped {};

	// 放置与召唤成功是不同的时点,盖放保留事件,不建立宣言或成功记录
	class SummonSet {};

	class SummonAttempt
	{
	public:
		state::reference_slot_type card;
		domain::SummonMethod method;
		domain::Placement from;
		state::reference_slots_type materials;
		std::optional<dsl::SpecialSummonRoute> limit;
	};

	class SummonPlacement : public std::variant<SummonSkipped, SummonSet, SummonAttempt>
	{
	public:
		using variant::variant;
	};
}
