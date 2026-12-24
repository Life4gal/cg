#include <cg/flow/player_session.hpp>

#include <algorithm>

#include <cg/state/query.hpp>
#include <cg/execution/summon/normal_summon_rules.hpp>
#include <cg/flow/detail/session.hpp>

namespace cg::flow
{
	namespace
	{
		// 只接受视图中的规范位置,对手的手牌、牌组等隐藏区域没有逆映射
		[[nodiscard]] auto resolve_location(const state::State& state, const domain::Player viewer, const CardLocation& location) noexcept -> state::optional_slot_type
		{
			const state::Query query{state};

			using enum domain::Zone;

			if (location.zone == HAND || location.zone == GRAVEYARD)
			{
				if (location.player != viewer || !location.index || location.column)
				{
					return nullptr;
				}

				const auto cards = query.collect_zone_card(viewer, location.zone);
				return *location.index < cards.size() ? &cards[*location.index].get() : nullptr;
			}

			if (location.index)
			{
				return nullptr;
			}

			if (location.zone == EXTRA_MONSTER && !location.player && location.column && std::ranges::contains(domain::extra_columns, *location.column))
			{
				return query.select_location_card(viewer, domain::ExtraMonsterLocation{*location.column});
			}

			if (location.player != domain::Player::FIRST && location.player != domain::Player::SECOND)
			{
				return nullptr;
			}

			if (location.zone == FIELD_SPELL && !location.column)
			{
				return query.select_location_card(*location.player, domain::FieldSpellLocation{});
			}

			if (!location.column || !std::ranges::contains(domain::field_columns, *location.column))
			{
				return nullptr;
			}

			if (location.zone == MONSTER)
			{
				return query.select_location_card(*location.player, domain::MonsterLocation{*location.column});
			}

			if (location.zone == SPELL_TRAP)
			{
				return query.select_location_card(*location.player, domain::SpellTrapLocation{*location.column});
			}

			return nullptr;
		}

		// 单次请求内解析当前视图位置,只转换身份,合法性统一由DuelSession校验
		class ActionMapper
		{
		public:
			std::reference_wrapper<const HandleTable> handles;
			std::reference_wrapper<const state::State> state;
			domain::Player player;

			[[nodiscard]] auto source(const CardLocation& location) const noexcept -> result_type<Handle>
			{
				const auto card = resolve_location(state, player, location);
				const auto handle = card && card->controller() == player ? handles.get().handle_of(*card) : std::nullopt;
				if (!handle.has_value())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid action source");
				}

				return *handle;
			}

			[[nodiscard]] auto operator()(const action::AdvancePhase& advance) const noexcept -> result_type<DuelAction>
			{
				return DuelAction{AdvancePhaseAction{advance.destination}};
			}

			[[nodiscard]] auto operator()(const action::NormalSummon& summon) const noexcept -> result_type<DuelAction>
			{
				if (!summon.valid_locations())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid normal summon positions");
				}

				const auto card = source(summon.card);
				if (!card)
				{
					return std::unexpected{card.error()};
				}

				// 共享格位按实际控制者排序,玩家点击顺序不进入权威记录
				state::reference_slots_type materials;
				for (const auto& location: summon.tributes)
				{
					const auto tribute = resolve_location(state, player, location);
					if (!tribute)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute position");
					}

					materials.emplace_back(*tribute);
				}

				std::ranges::sort(
					materials,
					{},
					[this](const state::reference_slot_type tribute) noexcept -> execution::NormalSummonTribute
					{
						return execution::normal_summon_tribute(player, tribute);
					}
				);

				handles_type tributes;
				for (const auto material: materials)
				{
					const auto handle = handles.get().handle_of(material);
					if (!handle)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid tribute handle");
					}

					tributes.push_back(*handle);
				}

				return DuelAction{NormalSummonAction
						{
								.card = *card,
								.column = summon.column,
								.tributes = std::move(tributes),
								.type = summon.type
						}};
			}

			[[nodiscard]] auto operator()(const action::SpecialSummon& summon) const noexcept -> result_type<DuelAction>
			{
				if (!summon.valid_locations() || summon.card.player != player)
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid special summon positions");
				}

				const state::Query query{state};
				const auto cards = query.collect_zone_card(player, summon.card.zone);
				if (*summon.card.index >= cards.size())
				{
					return fail(domain::RejectReason::INVALID_TARGET, "invalid special summon source");
				}

				SpecialSummonAction action
				{
						.card = *handles.get().handle_of(cards[*summon.card.index]),
						.route = summon.route,
						.parameters = {},
						.player = summon.player,
						.placement = summon.placement,
				};

				if (const auto* materials = std::get_if<action::SpecialSummon::synchro_materials_type>(&summon.parameters))
				{
					const auto tuner = source(materials->tuner);
					if (!tuner.has_value())
					{
						return std::unexpected{tuner.error()};
					}

					for (auto& selected = action.parameters.emplace<SpecialSummonAction::synchro_materials_type>(*tuner, handles_type{});
					     const auto& location: materials->non_tuners)
					{
						const auto handle = source(location);
						if (!handle.has_value())
						{
							return std::unexpected{handle.error()};
						}

						selected.non_tuners.push_back(*handle);
					}
				}
				else if (const auto* xyz = std::get_if<action::SpecialSummon::xyz_materials_type>(&summon.parameters))
				{
					for (auto& selected = action.parameters.emplace<SpecialSummonAction::xyz_materials_type>();
					     const auto& location: xyz->cards)
					{
						const auto handle = source(location);
						if (!handle.has_value())
						{
							return std::unexpected{handle.error()};
						}

						selected.cards.push_back(*handle);
					}
				}
				else if (const auto* link = std::get_if<action::SpecialSummon::link_materials_type>(&summon.parameters))
				{
					for (auto& selected = action.parameters.emplace<SpecialSummonAction::link_materials_type>();
					     const auto& location: link->cards)
					{
						const auto handle = source(location);
						if (!handle.has_value())
						{
							return std::unexpected{handle.error()};
						}

						selected.cards.push_back(*handle);
					}
				}
				else if (const auto* inputs = std::get_if<action::SpecialSummon::inputs_type>(&summon.parameters))
				{
					auto& selected_groups = std::get<SpecialSummonAction::input_type>(action.parameters).groups;
					for (const auto& group: inputs->groups)
					{
						auto& selected = selected_groups.emplace_back();
						for (const auto& location: group)
						{
							if (*location.index >= cards.size())
							{
								return fail(domain::RejectReason::INVALID_TARGET, "invalid special summon input position");
							}

							selected.push_back(*handles.get().handle_of(cards[*location.index]));
						}
					}
				}

				return DuelAction{std::move(action)};
			}

			[[nodiscard]] auto operator()(const action::FlipSummon& summon) const noexcept -> result_type<DuelAction>
			{
				return source(summon.card).transform(
					[](const Handle card) noexcept -> DuelAction
					{
						return FlipSummonAction{card};
					}
				);
			}

			[[nodiscard]] auto operator()(const action::ChangePosition& change) const noexcept -> result_type<DuelAction>
			{
				return source(change.card).transform(
					[&](const Handle card) noexcept -> DuelAction
					{
						return ChangePositionAction{.card = card, .position = change.position};
					}
				);
			}

			[[nodiscard]] auto operator()(const action::DeclareAttack& attack) const noexcept -> result_type<DuelAction>
			{
				const auto attacker = source(attack.attacker);
				if (!attacker)
				{
					return std::unexpected{attacker.error()};
				}

				std::optional<Handle> target;
				if (attack.target)
				{
					const auto card = resolve_location(state, player, *attack.target);
					target = card ? handles.get().handle_of(*card) : std::nullopt;
					if (!target)
					{
						return fail(domain::RejectReason::INVALID_TARGET, "invalid attack target");
					}
				}

				return DuelAction{DeclareAttackAction{.attacker = *attacker, .target = target}};
			}

			[[nodiscard]] auto operator()(const action::Activate& activate) const noexcept -> result_type<DuelAction>
			{
				return source(activate.card).transform(
					[&](const Handle card) noexcept -> DuelAction
					{
						return ActivateAction{.card = card, .effect = activate.effect};
					}
				);
			}

			[[nodiscard]] auto operator()(const action::SetSpellTrap& set) const noexcept -> result_type<DuelAction>
			{
				return source(set.card).transform(
					[&](const Handle card)noexcept -> DuelAction
					{
						return SetSpellTrapAction{.card = card, .placement = set.placement};
					}
				);
			}
		};
	}

	// ReSharper disable once CppMemberFunctionMayBeConst
	auto PlayerSession::start(const ActionId& id, const PlayerAction& input) noexcept -> progress_result_type
	{
		auto& session = session_.get();
		const auto& duel = session.duel_;
		const auto player = builder_.viewer();

		if (session.action_)
		{
			return detail::busy();
		}
		if (!duel.initialized())
		{
			return fail(domain::RejectReason::NOT_INITIALIZED, "duel not initialized");
		}
		if (id != ActionId{.session = session.id_.session, .revision = session.action_revision_} || player != duel.turn().turn_player())
		{
			return fail(domain::RejectReason::INVALID_TARGET, "invalid action id or player");
		}

		const ActionMapper mapper{.handles = duel.handles(), .state = duel.state(), .player = player};
		auto action = std::visit(mapper, input);
		if (!action)
		{
			return std::unexpected{std::move(action.error())};
		}

		return session.start(*std::move(action));
	}
}
