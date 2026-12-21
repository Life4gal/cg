#pragma once

#include <variant>

namespace cg::execution
{
	class CancelAttack {};

	class DirectAttack {};

	// 卷回时明确放弃、直接攻击或改选怪兽
	// 目标分别以实例、句柄或本席位置表达
	template<typename AttackTarget>
	class AttackChoice : public std::variant<CancelAttack, DirectAttack, AttackTarget>
	{
	public:
		using std::variant<CancelAttack, DirectAttack, AttackTarget>::variant;
	};
}
