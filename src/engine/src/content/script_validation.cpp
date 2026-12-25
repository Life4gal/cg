#include <cg/content/script_validation.hpp>

#include <algorithm>
#include <bit>
#include <format>
#include <ranges>

#include <cg/domain/field.hpp>
#include <cg/dsl/expression_names.hpp>
#include <cg/content/types.hpp>
#include <cg/content/vocabulary.hpp>

namespace cg::content
{
	namespace
	{
		using dsl::TypeId;
		using dsl::Phase;
		using dsl::Primitive;
		using dsl::PrimitiveKind;

		// 只对怪兽有意义的标签
		constexpr utility::EnumMask monster_only_tags
		{
				domain::CardSubtype::FLIP,
				domain::CardSubtype::SPECIAL_SUMMON,
				domain::CardSubtype::EFFECT,
				domain::CardSubtype::FUSION,
				domain::CardSubtype::SYNCHRO,
				domain::CardSubtype::XYZ,
				domain::CardSubtype::PENDULUM,
				domain::CardSubtype::LINK,
				domain::CardSubtype::TRAP_MONSTER,
				domain::CardSubtype::TOKEN_MONSTER,
				domain::CardSubtype::SPIRIT,
				domain::CardSubtype::UNION,
				domain::CardSubtype::GEMINI,
				domain::CardSubtype::TUNER,
				domain::CardSubtype::TOON,
		};

		// 只对魔法有意义的标签(RITUAL/NORMAL魔法怪兽都可以用)
		constexpr utility::EnumMask spell_only_tags
		{
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
		};

		// 只对陷阱有意义的标签
		constexpr utility::EnumMask trap_only_tags
		{
				domain::CardSubtype::COUNTER,
		};

		// 怪兽不能带的标签(魔法/陷阱专属 + 永续)
		constexpr utility::EnumMask monster_forbidden_tags
		{
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
				domain::CardSubtype::COUNTER,
		};

		// 魔法卡的"类别"标签互斥
		constexpr utility::EnumMask spell_exclusive_tags
		{
				domain::CardSubtype::NORMAL,
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::QUICK_PLAY,
				domain::CardSubtype::EQUIP,
				domain::CardSubtype::FIELD,
				domain::CardSubtype::RITUAL,
		};

		// 陷阱不能带的标签
		constexpr utility::EnumMask trap_forbidden_tags
		{
				domain::CardSubtype::RITUAL,
		};

		// 陷阱卡的"类别"标签互斥
		constexpr utility::EnumMask trap_exclusive_tags
		{
				domain::CardSubtype::NORMAL,
				domain::CardSubtype::CONTINUOUS,
				domain::CardSubtype::COUNTER,
		};

		[[nodiscard]] auto check_identity(const dsl::CardScript& script, const std::string_view path) noexcept -> std::optional<Diagnostic>
		{
			using domain::CardSubtype;

			const auto& identity = script.identity;
			const auto tags = identity.subtypes;

			const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity.kind);
			const auto spell = std::holds_alternative<dsl::CardIdentity::Spell>(identity.kind);

			const auto name = monster ? "monster" : spell ? "spell" : "trap";
			auto location = std::format("{}.identity.{}.tags", path, name);

			const auto [forbidden, exclusive] = [&] noexcept -> std::pair<utility::EnumMask<CardSubtype>, utility::EnumMask<CardSubtype>>
			{
				if (monster)
				{
					return std::make_pair(monster_forbidden_tags, utility::EnumMask{CardSubtype::NORMAL, CardSubtype::EFFECT});
				}

				if (spell)
				{
					return std::make_pair(monster_only_tags.unite(trap_only_tags), spell_exclusive_tags);
				}

				return std::make_pair(monster_only_tags.unite(spell_only_tags).unite(trap_forbidden_tags), trap_exclusive_tags);
			}();

			if (!tags.intersect(forbidden).empty())
			{
				return Diagnostic{.path = std::move(location), .message = "tag is not allowed for this card kind"};
			}
			if (tags.intersect(exclusive).size() > 1)
			{
				return Diagnostic{.path = std::move(location), .message = "tags are mutually exclusive"};
			}
			if (monster == nullptr)
			{
				if (script.effects.empty())
				{
					return Diagnostic{.path = std::string{path}, .message = "card without effects must be a monster"};
				}

				return std::nullopt;
			}

			if (tags.contains(CardSubtype::LINK) && tags.contains(CardSubtype::PENDULUM))
			{
				return Diagnostic{.path = std::move(location), .message = "pendulum and link are mutually exclusive"};
			}
			if (tags.contains(CardSubtype::PENDULUM) && !monster->pendulum_scale())
			{
				return Diagnostic{.path = std::move(location), .message = "tag `PENDULUM` requires `pendulum` data"};
			}
			if (tags.contains(CardSubtype::LINK) && !monster->link())
			{
				return Diagnostic{.path = std::move(location), .message = "tag `LINK` requires `link_marker` data"};
			}
			if (monster->link())
			{
				if (
					monster->link()->link_markers.empty() ||
					!tags.intersect({CardSubtype::FUSION, CardSubtype::SYNCHRO, CardSubtype::XYZ, CardSubtype::RITUAL, CardSubtype::PENDULUM}).empty()
				)
				{
					return Diagnostic{.path = std::move(location), .message = "invalid link monster identity"};
				}
			}
			if (const auto* leveled = monster->leveled();
				leveled &&
				!std::to_underlying(leveled->level) &&
				!tags.contains(CardSubtype::TOKEN_MONSTER)
			)
			{
				return Diagnostic{.path = std::format("{}.identity.monster.level", path), .message = "expected a positive level"};
			}
			if (!script.effects.empty() && tags.contains(CardSubtype::NORMAL))
			{
				return Diagnostic{.path = std::move(location), .message = "monster with effects must not have `NORMAL` tag"};
			}
			if (script.effects.empty() && tags.contains(CardSubtype::EFFECT))
			{
				return Diagnostic{.path = std::move(location), .message = "monster without effects must not have `EFFECT` tag"};
			}

			return std::nullopt;
		}

		enum class Selection : std::uint8_t
		{
			INTERACTIVE,
			PRESELECTED,
		};

		enum class StatementRoot : std::uint8_t
		{
			OTHER,
			UNTARGETED_COST,
			RESOLUTION,
		};

		enum class CallSite : std::uint8_t
		{
			EXPRESSION,
			STATEMENT,
			ACTION_WITH_CONJUNCTION,
			MODIFIER,
		};

		class Validator
		{
		public:
			// 一条效果共享绑定,分支和循环退出时只去掉本层新建的绑定
			using binding_type = std::pair<dsl::BindingId, TypeId>;

		private:
			std::reference_wrapper<const Vocabulary> vocabulary_;
			TypeId type_state_key_;
			TypeId type_void_;
			TypeId type_boolean_;
			TypeId type_integer_;
			TypeId type_card_;
			TypeId type_group_;

			std::reference_wrapper<const dsl::CardScript> script_;

			std::vector<binding_type> bindings_;
			Phase phase_;
			bool activation_condition_;
			std::optional<Diagnostic> error_;

			auto fail(const std::string_view path, std::string message) noexcept -> void
			{
				if (!error_)
				{
					error_.emplace(std::string{path}, std::move(message));
				}
			}

			auto bind(const dsl::BindingId id, const TypeId type, const std::string_view path) noexcept -> void
			{
				if (!id.valid() || std::ranges::contains(bindings_, id, &binding_type::first))
				{
					fail(path, "invalid or duplicate binding");
				}
				else if (type == type_void_)
				{
					fail(path, "cannot bind a void result");
				}
				else
				{
					bindings_.emplace_back(id, type);
				}
			}

			auto check_state(const dsl::Expression& argument, const Primitive primitive, const std::string_view path) noexcept -> void
			{
				const auto* literal = std::get_if<dsl::Literal>(&argument);
				const auto* symbol = literal ? std::get_if<dsl::Literal::Symbol>(&literal->value) : nullptr;
				if (symbol == nullptr)
				{
					fail(path, "expected a state symbol");
					return;
				}

				const auto it = std::ranges::find(script_.get().states, dsl::StateKey{symbol->value}, &dsl::StateDeclaration::key);
				const auto player = primitive == Primitive::SET_PLAYER_STATE || primitive == Primitive::HAS_PLAYER_STATE || primitive == Primitive::PLAYER_STATE;
				if (it == script_.get().states.end())
				{
					fail(path, "undeclared state");
				}
				else if (it->scope != (player ? dsl::StateScope::PLAYER : dsl::StateScope::CARD))
				{
					fail(path, "wrong scope for state " + it->name);
				}
			}

			auto check_arguments(const dsl::PrimitiveDefinition& definition, const dsl::ExpressionList& args, const std::string_view path, const TypeId element = {}) noexcept -> void
			{
				if (args.size() > definition.params.size())
				{
					fail(path, "too many arguments");
				}

				for (std::size_t index = 0; !error_ && index < definition.params.size(); ++index)
				{
					const auto& param = definition.params[index];
					const auto item = std::format("{}.{}", path, param.name);

					if (index >= args.size())
					{
						if (param.required)
						{
							fail(item, "missing required argument");
						}
						continue;
					}

					if (const auto* scoped = std::get_if<dsl::ParamDefinition::Scoped>(&param.kind))
					{
						check(args[index], scoped->type, item, scoped->element);
					}
					else
					{
						const auto type = std::get<dsl::ParamDefinition::Value>(param.kind).type;
						check(args[index], type, item, element);
						if (!error_ && type == type_state_key_)
						{
							check_state(args[index], definition.primitive, item);
						}
					}
				}
			}

			auto call(const Primitive primitive, const dsl::ExpressionList& args, const CallSite site, const std::string_view path, const TypeId element = {}) noexcept -> TypeId
			{
				const auto* definition = vocabulary_.get().find(primitive);
				if (definition == nullptr)
				{
					fail(path, "unknown primitive");
					return {};
				}

				const auto kind = definition->kind;
				const auto is_expression = kind == PrimitiveKind::PREDICATE || kind == PrimitiveKind::QUERY;

				if ((site == CallSite::EXPRESSION) != is_expression || (site == CallSite::MODIFIER) != (kind == PrimitiveKind::STATIC))
				{
					fail(path, std::format("invalid use of primitive '{}'", definition->name));
				}
				else if (site == CallSite::ACTION_WITH_CONJUNCTION && kind != PrimitiveKind::ACTION)
				{
					// 选卡只提供后续动作的参数,时点由使用选卡结果的动作决定
					fail(std::format("{}.conjunction", path), "only actions can have a conjunction");
				}
				else if (!definition->phases.contains(phase_))
				{
					fail(path, std::format("primitive `{}` is not usable in the `{}` phase", definition->name, utility::to_string(phase_)));
				}
				else if (primitive == Primitive::CANDIDATE_CARD && element != type_card_)
				{
					fail(path, "$ requires a card candidate");
				}

				check_arguments(*definition, args, std::format("{}.args", path), element);
				const auto requires_source = primitive == Primitive::CAN_LINK_SUMMON || primitive == Primitive::CAN_SYNCHRO_SUMMON;
				// 防止召唤素材筛选递归调用可行性查询
				if (!error_ && (requires_source || primitive == Primitive::CAN_XYZ_SUMMON) && !activation_condition_)
				{
					fail(path, "summon feasibility query requires an activation condition");
				}
				if (!error_ && (requires_source || primitive == Primitive::LINK_SUMMON_AFTER_RESOLUTION || primitive == Primitive::SYNCHRO_SUMMON_AFTER_RESOLUTION))
				{
					if (const auto* material = std::get_if<dsl::PrimitiveCall>(&args[0]);
						!material || material->primitive != Primitive::THIS_CARD)
					{
						fail(path, "required_material must be this_card");
					}
				}
				if (!error_ && primitive == Primitive::SPECIAL_SUMMON)
				{
					// 常量在加载时检查,链接怪兽等限制仍按实际特殊召唤的卡判断
					if (const auto* positions = std::get_if<dsl::EnumSetConstant>(&args[2]);
						positions && (positions->mask == 0 || (positions->mask & domain::face_up_positions.value()) != positions->mask))
					{
						fail(std::format("{}.args.positions", path), "expected a non-empty set of face-up positions");
					}
				}
				if (!error_ && primitive == Primitive::GRANT_NORMAL_SUMMON && args.size() > 2)
				{
					if (const auto* positions = std::get_if<dsl::EnumSetConstant>(&args[2]);
						positions && (positions->mask == 0 || (positions->mask & domain::normal_summon_positions.value()) != positions->mask))
					{
						fail(std::format("{}.args.positions", path), "expected face-up attack or face-down defense");
					}
				}
				return definition->returns;
			}

			auto infer(const dsl::Expression& expression, const std::string_view path, const TypeId element) noexcept -> TypeId
			{
				if (const auto* literal = std::get_if<dsl::Literal>(&expression))
				{
					if (const auto* symbol = std::get_if<dsl::Literal::Symbol>(&literal->value))
					{
						const auto* type = vocabulary_.get().types().find(symbol->type);

						if (type == nullptr || (type->value_class != dsl::ValueClass::ENUM && type->value_class != dsl::ValueClass::SYMBOL))
						{
							fail(path, "invalid symbol type");
						}
						else if (type->value_class == dsl::ValueClass::ENUM && type->symbol_resolver.symbol(type->symbol_resolver.symbol_name(symbol->value)) != symbol->value)
						{
							fail(path, "invalid enum value");
						}

						return symbol->type;
					}

					return std::holds_alternative<bool>(literal->value) ? type_boolean_ : type_integer_;
				}
				if (const auto* enums = std::get_if<dsl::EnumSetConstant>(&expression))
				{
					const auto* type = vocabulary_.get().types().find(enums->type);

					if (type == nullptr || type->value_class != dsl::ValueClass::ENUM_SET)
					{
						fail(path, "invalid enum set type");
						return {};
					}
					for (auto bits = enums->mask; bits != 0; bits &= bits - 1)
					{
						if (type->symbol_resolver.symbol_name(std::countr_zero(bits)).empty())
						{
							fail(path, "invalid enum set member");
						}
					}

					return enums->type;
				}
				if (const auto* binding = std::get_if<dsl::BindingRef>(&expression))
				{
					const auto it = std::ranges::find(bindings_, binding->id, &binding_type::first);
					if (it == bindings_.end())
					{
						fail(path, "unknown binding");
						return {};
					}

					return it->second;
				}
				if (const auto* query = std::get_if<dsl::PrimitiveCall>(&expression))
				{
					return call(query->primitive, query->args, CallSite::EXPRESSION, path, element);
				}
				if (const auto* operation = std::get_if<dsl::BooleanOperation>(&expression))
				{
					const auto negation = operation->op == dsl::BooleanOperator::NOT;
					if (operation->op > dsl::BooleanOperator::NOT || (negation ? operation->operands.size() != 1 : operation->operands.size() < 2))
					{
						fail(path, "invalid boolean operation");
						return {};
					}

					const auto name = dsl::boolean_operator_names[std::to_underlying(operation->op)];
					for (const auto [index, operand]: operation->operands | std::views::enumerate)
					{
						check(operand, type_boolean_, negation ? std::format("{}.not", path) : std::format("{}.{}[{}]", path, name, index), element);
					}

					return type_boolean_;
				}
				if (const auto* comparison = std::get_if<dsl::CompareOperation>(&expression))
				{
					if (comparison->op > dsl::CompareOperator::GREATER_EQUAL || comparison->operands.size() != 2)
					{
						fail(path, "invalid comparison");
						return {};
					}

					const auto name = dsl::compare_operator_names[std::to_underlying(comparison->op)];
					const auto lhs = infer(comparison->operands[0], std::format("{}.{}[0]", path, name), element);
					const auto equality = comparison->op == dsl::CompareOperator::EQUAL || comparison->op == dsl::CompareOperator::NOT_EQUAL;

					if (lhs != type_integer_ && !(equality && (lhs == type_card_ || lhs == type_group_)))
					{
						fail(path, "unsupported comparison");
					}

					check(comparison->operands[1], lhs, std::format("{}.{}[1]", path, name), element);
					return type_boolean_;
				}
				if (const auto* arithmetic = std::get_if<dsl::ArithmeticOperation>(&expression))
				{
					if (arithmetic->op > dsl::ArithmeticOperator::MAX || arithmetic->operands.size() != 2)
					{
						fail(path, "invalid arithmetic operation");
						return {};
					}

					const auto name = dsl::arithmetic_operator_names[std::to_underlying(arithmetic->op)];

					check(arithmetic->operands[0], type_integer_, std::format("{}.{}[0]", path, name), element);
					check(arithmetic->operands[1], type_integer_, std::format("{}.{}[1]", path, name), element);
					return type_integer_;
				}

				fail(path, "unknown expression");
				return {};
			}

			auto check(const dsl::Expression& expression, const TypeId expected, const std::string_view path, const TypeId element = {}) noexcept -> void
			{
				if (error_)
				{
					return;
				}

				const auto type = infer(expression, path, element);
				if (!error_ && type != expected)
				{
					fail(path, std::format("expected {}, got {}", vocabulary_.get().types().find(expected)->name, vocabulary_.get().types().find(type)->name));
				}
			}

			auto statements(
				const dsl::StatementList& list,
				const Phase phase,
				const std::string_view path,
				const Selection selection = Selection::INTERACTIVE,
				const StatementRoot root = StatementRoot::OTHER
			) noexcept -> void
			{
				phase_ = phase;
				for (const auto [index, statement]: list | std::views::enumerate)
				{
					if (error_)
					{
						return;
					}

					const auto item = std::format("{}[{}]", path, index);
					if (const auto* action = std::get_if<dsl::ActionCall>(&statement))
					{
						// 试算不模拟素材移动,因此后续代价和对象不能依赖支付后的局面
						if (
							action->primitive == Primitive::DETACH_OVERLAY &&
							(
								root != StatementRoot::UNTARGETED_COST ||
								list.size() != 1 ||
								action->conjunction != dsl::Conjunction::NONE ||
								action->binding.has_value()
							)
						)
						{
							fail(item, "detach_overlay requires a sole top-level cost without targets");
							return;
						}
						if (
							(
								action->primitive == Primitive::SYNCHRO_SUMMON_AFTER_RESOLUTION ||
								action->primitive == Primitive::XYZ_SUMMON_AFTER_RESOLUTION ||
								action->primitive == Primitive::LINK_SUMMON_AFTER_RESOLUTION
							) &&
							(
								root != StatementRoot::RESOLUTION ||
								list.size() != 1 ||
								action->conjunction != dsl::Conjunction::NONE ||
								action->binding.has_value()
							)
						)
						{
							fail(item, "summon after resolution must be the sole resolution statement");
							return;
						}
						if (selection == Selection::PRESELECTED && action->primitive == Primitive::PICK_COST)
						{
							fail(item, "declare special summon selections in inputs");
							return;
						}

						const auto site = action->conjunction == dsl::Conjunction::NONE ? CallSite::STATEMENT : CallSite::ACTION_WITH_CONJUNCTION;
						const auto type = call(action->primitive, action->args, site, item);
						if (action->binding && !error_)
						{
							bind(*action->binding, type, item + ".bind");
						}
					}
					else if (const auto* guard = std::get_if<dsl::Guard>(&statement))
					{
						check(guard->condition, type_boolean_, item + ".guard");
					}
					else if (const auto* branch = std::get_if<dsl::If>(&statement))
					{
						check(branch->condition, type_boolean_, item + ".if");
						const auto size = bindings_.size();
						statements(branch->then_body, phase, item + ".then", selection);
						bindings_.resize(size);
						statements(branch->else_body, phase, item + ".else", selection);
						bindings_.resize(size);
					}
					else if (const auto* loop = std::get_if<dsl::ForEach>(&statement))
					{
						check(loop->group, type_group_, item + ".foreach");
						const auto size = bindings_.size();
						bind(loop->binding, type_card_, item + ".as");
						statements(loop->body, phase, item + ".do", selection);
						bindings_.resize(size);
					}
				}
			}

			auto special_summon(const dsl::SpecialSummonSpec& spec, const std::string& path) noexcept -> void
			{
				if (spec.condition)
				{
					check(*spec.condition, type_boolean_, path + ".condition");
				}

				// 只借用选卡签名。输入表达式处于 REQUIRE 阶段,逐项绑定供后续输入和支付引用
				for (const auto [index, input]: spec.inputs | std::views::enumerate)
				{
					const auto item = std::format("{}.inputs[{}]", path, index);
					check_arguments(*vocabulary_.get().find(Primitive::PICK_COST), input.cards, item);
					if (error_)
					{
						return;
					}

					for (const auto field: {0uz, 1uz})
					{
						if (const auto* set = std::get_if<dsl::EnumSetConstant>(&input.cards[field]); set && !set->mask)
						{
							fail(item + (field == 0 ? ".players" : ".zones"), "expected a non-empty selection scope");
						}
					}
					const auto number = [](const dsl::Expression& expression) noexcept -> const dsl::Literal::number_type*
					{
						const auto* literal = std::get_if<dsl::Literal>(&expression);
						return literal ? std::get_if<dsl::Literal::number_type>(&literal->value) : nullptr;
					};
					const auto* min = number(input.cards[2]);
					const auto* max = number(input.cards[3]);
					if (min && *min < 0)
					{
						fail(item + ".min", "expected a non-negative minimum");
					}
					if (max && *max < (min ? *min : 0))
					{
						fail(item + ".max", "invalid selection range");
					}
					bind(input.binding, type_group_, item + ".bind");
				}
				statements(spec.cost, Phase::COST, path + ".cost", Selection::PRESELECTED);
			}

			auto summon(const dsl::SummonProcedure& procedure, const std::string& path) noexcept -> void
			{
				bindings_.clear();
				phase_ = Phase::REQUIRE;
				std::visit(
					utility::Overloaded
					{
							[&](const dsl::FusionProcedure& body) noexcept -> void
							{
								for (const auto [index, material]: body.materials | std::views::enumerate)
								{
									if (const auto* filter = std::get_if<dsl::Expression>(&material.selector))
									{
										check(*filter, type_boolean_, std::format("{}.materials[{}].filter", path, index), type_card_);
									}
								}
							},
							[&](const dsl::SynchroProcedure& body) noexcept -> void
							{
								const auto& identity = script_.get().identity;
								const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity.kind);

								if (
									!monster ||
									!identity.subtypes.contains(domain::CardSubtype::SYNCHRO) ||
									!monster->leveled() ||
									!std::to_underlying(monster->leveled()->level) ||
									identity.subtypes.contains(domain::CardSubtype::XYZ)
								)
								{
									fail(path, "synchro requires a SYNCHRO monster with a level");
								}
								if (
									!body.min_non_tuners ||
									(body.max_non_tuners && *body.max_non_tuners < body.min_non_tuners)
								)
								{
									fail(path, "invalid non-tuner count range");
								}

								check(body.tuner, type_boolean_, path + ".tuner", type_card_);
								check(body.non_tuner, type_boolean_, path + ".non_tuner", type_card_);
							},
							[&](const dsl::XyzProcedure& body) noexcept -> void
							{
								const auto& identity = script_.get().identity;
								const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&identity.kind);
								const auto* standard = std::get_if<dsl::XyzProcedure::Standard>(&body.method);
								if (
									!monster ||
									!identity.subtypes.contains(domain::CardSubtype::XYZ) ||
									identity.subtypes.contains(domain::CardSubtype::SYNCHRO) ||
									identity.subtypes.contains(domain::CardSubtype::LINK) ||
									!monster->xyz() ||
									!std::to_underlying(monster->xyz()->rank) ||
									(standard && (!std::to_underlying(standard->level) || !standard->count))
								)
								{
									fail(path, "invalid XYZ monster or material requirement");
								}

								check(body.material, type_boolean_, path + ".material", type_card_);
							},
							[&](const dsl::LinkProcedure& body) noexcept -> void
							{
								const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&script_.get().identity.kind);
								if (!monster || !monster->link())
								{
									fail(path, "link requires a link monster");
									return;
								}

								if (const auto rating = monster->link()->link_markers.size();
									!body.min_materials ||
									body.min_materials > rating ||
									(
										body.max_materials &&
										(
											*body.max_materials < body.min_materials ||
											*body.max_materials > rating
										)
									)
								)
								{
									fail(path, "invalid link material count range");
								}

								check(body.material, type_boolean_, path + ".material", type_card_);
							},
							[&](const dsl::RitualProcedure& body) noexcept -> void
							{
								check(body.material, type_boolean_, path + ".material", type_card_);
								check(body.level, type_integer_, path + ".level");
							},
							[&](const dsl::RuleSpecialProcedure& body) noexcept -> void
							{
								special_summon(body.spec, path);
							},
							[]([[maybe_unused]] const auto& unhandled) noexcept -> void
							{
								std::unreachable();
							}
					},
					procedure
				);
			}

			auto hint_timing(const dsl::ActivatedEffect& activated, const std::string& path) noexcept -> void
			{
				const auto& identity = script_.get().identity;
				const auto* card = std::get_if<dsl::CardActivation>(&activated.activation);
				const auto free_card =
						card &&
						!card->timing.has_value() &&
						(
							std::holds_alternative<dsl::CardIdentity::Trap>(identity.kind) ||
							identity.subtypes.contains(domain::CardSubtype::QUICK_PLAY)
						);

				if (!free_card && !std::holds_alternative<dsl::Quick>(activated.activation))
				{
					fail(path, "hint timing requires a free chain activation or quick effect");
					return;
				}

				// 只开放已有自由响应窗口且能够确定事发玩家的来源
				constexpr dsl::TriggerSource sources[]
				{
						domain::EventCode::NORMAL_SUMMON_SUCCESS,
						domain::EventCode::FLIP_SUMMON_SUCCESS,
						domain::EventCode::SPECIAL_SUMMON_SUCCESS,
						dsl::PeriodRef{domain::Phase::DRAW},
						dsl::PeriodRef{domain::Phase::STANDBY},
						dsl::PeriodRef{domain::Phase::MAIN_1},
						dsl::PeriodRef{domain::Phase::BATTLE},
						dsl::PeriodRef{domain::Phase::MAIN_2},
						dsl::PeriodRef{domain::Phase::END},
						dsl::PeriodRef{domain::DamageStep::START},
						dsl::PeriodRef{domain::DamageStep::BEFORE_CALCULATION},
						dsl::PeriodRef{domain::DamageStep::PERFORM_CALCULATION},
						dsl::PeriodRef{domain::DamageStep::AFTER_CALCULATION},
						dsl::PeriodRef{domain::DamageStep::END},
				};

				for (const auto [index, hint]: activated.hint_timing | std::views::enumerate)
				{
					const auto item = std::format("{}[{}]", path, index);
					if (hint.sides.empty() || !std::ranges::contains(sources, hint.source))
					{
						fail(item, "invalid hint sides or unsupported hint source");
						return;
					}

					for (const auto& previous: activated.hint_timing | std::views::take(index))
					{
						if (previous.source == hint.source && !previous.sides.intersect(hint.sides).empty())
						{
							fail(item, "duplicate hint timing for the same side");
							return;
						}
					}
				}
			}

			auto effect(const dsl::EffectBody& body, const std::string& path) noexcept -> void
			{
				bindings_.clear();
				const auto* passive = std::get_if<dsl::StaticEffect>(&body);
				phase_ = passive ? Phase::STATIC : Phase::REQUIRE;
				std::visit(
					[&]<typename T>(const T& definition) noexcept -> void
					{
						if constexpr (std::is_same_v<T, dsl::UnclassifiedSpecialSummon>)
						{
							this->special_summon(definition.spec, path);
						}
						else if (definition.condition)
						{
							activation_condition_ = std::is_same_v<T, dsl::ActivatedEffect>;
							this->check(*definition.condition, type_boolean_, path + ".condition", passive ? type_card_ : TypeId{});
							activation_condition_ = false;
						}
					},
					body
				);

				if (const auto* activated = std::get_if<dsl::ActivatedEffect>(&body))
				{
					const auto* trigger = std::get_if<dsl::Trigger>(&activated->activation);
					const auto* activation = std::get_if<dsl::CardActivation>(&activated->activation);
					const auto* spec = trigger ? &trigger->spec : activation && activation->timing ? &*activation->timing : nullptr;

					if (spec && spec->sources.empty())
					{
						fail(path + ".activation.source", "expected a trigger source");
					}
					if (spec && spec->condition)
					{
						check(*spec->condition, type_boolean_, path + ".activation.condition");
					}
					if (!activated->hint_timing.empty())
					{
						hint_timing(*activated, path + ".hint_timing");
					}

					const auto cost_root = activated->target.empty() ? StatementRoot::UNTARGETED_COST : StatementRoot::OTHER;
					statements(activated->cost, Phase::COST, path + ".cost", Selection::INTERACTIVE, cost_root);
					statements(activated->target, Phase::TARGET, path + ".target");
					statements(activated->effect, Phase::RESOLVE, path + ".effect", Selection::INTERACTIVE, StatementRoot::RESOLUTION);
				}
				else if (passive)
				{
					if (passive->apply_to.element != type_card_)
					{
						fail(path + ".apply_to", "expected a card candidate");
					}
					check(passive->apply_to.expression, type_boolean_, path + ".apply_to", type_card_);
					for (const auto [index, modifier]: passive->modifiers | std::views::enumerate)
					{
						call(modifier.primitive, modifier.args, CallSite::MODIFIER, std::format("{}.modifiers[{}]", path, index));
					}
				}
			}

		public:
			Validator(const Vocabulary& vocabulary, const dsl::CardScript& script) noexcept
				: vocabulary_{vocabulary},
				  type_state_key_{vocabulary.types().find("state_key")->id},
				  type_void_{vocabulary.types().find("void")->id},
				  type_boolean_{vocabulary.types().find("bool")->id},
				  type_integer_{vocabulary.types().find("int")->id},
				  type_card_{vocabulary.types().find("card")->id},
				  type_group_{vocabulary.types().find("group")->id},
				  script_{script},
				  phase_{Phase::REQUIRE},
				  activation_condition_{false} {}

			auto validate(const std::string_view path) noexcept -> std::optional<Diagnostic>
			{
				const auto& script = script_.get();

				for (const auto [index, state]: script.states | std::views::enumerate)
				{
					const auto item = std::format("{}.states.{}", path, state.name);
					const auto key = state.key();
					const auto first = std::ranges::find(script.states, key, &dsl::StateDeclaration::key);

					if (!key.valid() || first != script.states.begin() + index || state.scope > dsl::StateScope::PLAYER || state.lifetime > dsl::StateLifetime::MANUAL)
					{
						fail(item, "invalid or duplicate state declaration");
					}
					if (state.scope == dsl::StateScope::PLAYER && (state.lifetime == dsl::StateLifetime::FACE_UP_ONLY || state.lifetime == dsl::StateLifetime::UNTIL_CHAIN_END))
					{
						fail(item, "player state allows only UNTIL_END_OF_TURN / PERMANENT / MANUAL");
					}
				}

				for (const auto [index, procedure]: script.summons | std::views::enumerate)
				{
					summon(procedure, std::format("{}.summons[{}]", path, index));
				}

				for (const auto [index, entry]: script.effects | std::views::enumerate)
				{
					const auto item = std::format("{}.effects[{}]", path, index);

					if (entry.index != static_cast<dsl::EffectRef::index_type>(index) || (entry.mutex_indices && *entry.mutex_indices > entry.index))
					{
						fail(item, "invalid effect index");
					}
					if (entry.usage && (entry.usage->kind.empty() || entry.usage->count == 0))
					{
						fail(item + ".usage", "expected non-empty usage kinds and a positive count");
					}
					if (entry.usage && entry.usage->kind.contains(dsl::UsageKind::CHAIN_PER_CARD))
					{
						if (const auto* activated = std::get_if<dsl::ActivatedEffect>(&entry.body);
							!activated ||
							!std::holds_alternative<dsl::Quick>(activated->activation) ||
							entry.usage->verb != dsl::RestrictionVerb::ACTIVATE
						)
						{
							fail(item + ".usage", "CHAIN_PER_CARD requires a quick effect and ACTIVATE");
						}
					}

					effect(entry.body, item);
				}

				return std::move(error_);
			}
		};
	}

	auto validate_script(const Vocabulary& vocabulary, dsl::CardScript& script, const std::string_view path) noexcept -> std::optional<Diagnostic>
	{
		if (auto error = check_identity(script, path))
		{
			return error;
		}
		if (script.effects.size() > dsl::EffectRef::max_count)
		{
			return Diagnostic{.path = std::string{path}, .message = "too many effects"};
		}
		if (auto error = Validator{vocabulary, script}.validate(path))
		{
			return error;
		}
		if (const auto* monster = std::get_if<dsl::CardIdentity::Monster>(&script.identity.kind))
		{
			auto& tags = script.identity.subtypes;
			tags.add_with(script.effects.empty() ? domain::CardSubtype::NORMAL : domain::CardSubtype::EFFECT);

			if (monster->pendulum_scale())
			{
				tags.add_with(domain::CardSubtype::PENDULUM);
			}
			if (monster->link())
			{
				tags.add_with(domain::CardSubtype::LINK);
			}
		}

		return std::nullopt;
	}
}
