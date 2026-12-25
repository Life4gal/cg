#include <cg/client/session.hpp>

#include <algorithm>

#include <cg/client/summon_field.hpp>

namespace cg::client
{
	auto Session::refresh_normal_summon_choices(NormalSummonDraft& draft) const noexcept -> void
	{
		const auto& requirements = current_->actions->normal_summons[*draft.card.index];

		SummonField{current_->view}.update_normal_summon_choices(requirements, draft);
	}

	Session::Session(const session_type session, const domain::Player player) noexcept
		: session_{session},
		  player_{player},
		  next_request_{1} {}

	auto Session::apply(service::PlayerUpdate update) noexcept -> bool
	{
		const auto& view = update.view;
		if (view.viewer != player_ || !view.initialized)
		{
			return false;
		}

		if (update.pending && *update.pending)
		{
			const auto& decision = **update.pending;
			if (decision.id.session != session_ || decision.player != player_ || update.status != flow::SessionStatus::WAITING)
			{
				return false;
			}

			if (!decision.valid_for(view))
			{
				return false;
			}
		}

		cards_type cards{};
		cards_type specials{};
		if (const auto& actions = update.actions)
		{
			if (
				actions->id.session != session_ ||
				update.status != flow::SessionStatus::IDLE ||
				view.turn_player != player_ ||
				view.outcome.has_value() ||
				!update.pending.has_value()
			)
			{
				return false;
			}

			// 已离开的轮次不能重开,重复同步同一轮时保留当前编辑或提交状态
			if (last_revision_.has_value() && actions->id.revision <= *last_revision_)
			{
				if (actions->id.revision != *last_revision_ || current_->actions != actions)
				{
					return false;
				}

				current_->view.disclosures = std::move(update.view.disclosures);
				return true;
			}

			if (!actions->valid_for(view))
			{
				return false;
			}

			if (domain::is_main_phase(view.phase))
			{
				const SummonField field{view};
				cards = field.normal_summon_candidates(*actions);
				specials = field.special_summon_candidates(*actions);
			}

			last_revision_ = actions->id.revision;
		}

		current_ = std::move(update);
		reset_materials();
		refresh_actions();
		summonable_ = std::move(cards);
		special_summonable_ = std::move(specials);
		draft_ = EmptyDraft{};
		submitting_.reset();

		return true;
	}

	auto Session::current() const noexcept -> const std::optional<service::PlayerUpdate>&
	{
		return current_;
	}

	auto Session::pending() const noexcept -> const flow::PlayerDecisionView*
	{
		if (!current_.has_value())
		{
			return nullptr;
		}

		if (!current_->pending.has_value())
		{
			return nullptr;
		}

		const auto& pending = *current_->pending;
		if (!pending.has_value())
		{
			return nullptr;
		}

		return &*pending;
	}

	auto Session::submitting() const noexcept -> bool
	{
		return submitting_.has_value();
	}

	auto Session::synchro_material_question() const noexcept -> const flow::PlayerDecisionView::SynchroMaterialDecision*
	{
		const auto* question = pending();
		return question ? std::get_if<flow::PlayerDecisionView::SynchroMaterialDecision>(&question->payload) : nullptr;
	}

	auto Session::xyz_material_question() const noexcept -> const flow::PlayerDecisionView::XyzMaterialDecision*
	{
		const auto* question = pending();
		return question ? std::get_if<flow::PlayerDecisionView::XyzMaterialDecision>(&question->payload) : nullptr;
	}

	auto Session::link_material_question() const noexcept -> const flow::PlayerDecisionView::LinkMaterialDecision*
	{
		const auto* question = pending();
		return question ? std::get_if<flow::PlayerDecisionView::LinkMaterialDecision>(&question->payload) : nullptr;
	}

	auto Session::reset_materials() noexcept -> void
	{
		materials_.clear();

		if (const auto* synchro = synchro_material_question())
		{
			materials_.push_back(synchro->selection.required);
		}
		else if (const auto* link = link_material_question())
		{
			materials_.push_back(link->selection.required);
		}
	}

	auto Session::materials() const noexcept -> const std::vector<std::size_t>&
	{
		return materials_;
	}

	auto Session::material_choices() const noexcept -> std::vector<std::size_t>
	{
		const auto available = [&](const auto& selection) noexcept
		{
			// 连接值可能有多种分配,已经能确认的组仍可能允许追加素材
			const auto& candidates = selection.requirement.candidates;

			std::vector<std::size_t> result;
			for (auto index = 0uz; index < candidates.size(); ++index)
			{
				if (std::ranges::contains(materials_, index))
				{
					continue;
				}
				auto trial = materials_;
				if constexpr (requires { candidates[index].tuner; })
				{
					trial.insert(candidates[index].tuner ? trial.begin() : trial.end(), index);
				}
				else
				{
					trial.push_back(index);
				}

				if (selection.can_finish(trial))
				{
					result.push_back(index);
				}
			}

			return result;
		};

		if (const auto* synchro = synchro_material_question())
		{
			return available(synchro->selection);
		}
		if (const auto* xyz = xyz_material_question())
		{
			return available(xyz->selection);
		}
		if (const auto* link = link_material_question())
		{
			return available(link->selection);
		}

		return {};
	}

	auto Session::toggle_material(const std::size_t index) noexcept -> bool
	{
		const auto* synchro = synchro_material_question();
		const auto* link = link_material_question();
		if (
			(synchro && index == synchro->selection.required) ||
			(link && index == link->selection.required)
		)
		{
			return false;
		}

		if (const auto found = std::ranges::find(materials_, index);
			found != materials_.end())
		{
			if (synchro && found == materials_.begin())
			{
				reset_materials();
			}
			else
			{
				materials_.erase(found);
			}

			return true;
		}

		if (!std::ranges::contains(material_choices(), index))
		{
			return false;
		}

		const auto tuner = synchro && synchro->selection.requirement.candidates[index].tuner;
		materials_.insert(tuner ? materials_.begin() : materials_.end(), index);
		return true;
	}

	auto Session::materials_complete() const noexcept -> bool
	{
		if (const auto* synchro = synchro_material_question())
		{
			return synchro->selection.accepts(materials_);
		}
		if (const auto* xyz = xyz_material_question())
		{
			return xyz->selection.accepts(materials_);
		}
		if (const auto* link = link_material_question())
		{
			return link->selection.accepts(materials_);
		}

		return false;
	}

	auto Session::should_pass(const Timing timing) const noexcept -> bool
	{
		const auto* decision = pending();
		if (timing == Timing::ON || !decision)
		{
			return false;
		}

		const auto& question = decision->payload;
		if (const auto* response = std::get_if<flow::PlayerDecisionView::ChainResponseDecision>(&question))
		{
			return timing == Timing::OFF || (response->length == 0 && !response->has_hint);
		}

		const auto* order = std::get_if<flow::PlayerDecisionView::TriggerOrderDecision>(&question);
		return timing == Timing::OFF && order && order->optional;
	}

	auto Session::should_advance() const noexcept -> bool
	{
		if (
			submitting() ||
			choices_.size() != 1 ||
			!std::holds_alternative<flow::action::AdvancePhase>(choices_.front())
		)
		{
			return false;
		}

		const auto phase = current_->view.phase;
		return phase == domain::Phase::DRAW || phase == domain::Phase::STANDBY || phase == domain::Phase::END;
	}

	auto Session::choices() const noexcept -> std::span<const flow::PlayerAction>
	{
		return choices_;
	}

	auto Session::choose(const std::size_t index) noexcept -> std::optional<ActionRequest>
	{
		if (
			submitting() ||
			normal_summon_draft() ||
			special_summon_draft() ||
			index >= choices_.size()
		)
		{
			return std::nullopt;
		}

		return submit(choices_[index]);
	}

	auto Session::normal_summon_candidates() const noexcept -> const cards_type&
	{
		return summonable_;
	}

	auto Session::normal_summon_draft() const noexcept -> const NormalSummonDraft*
	{
		return std::get_if<NormalSummonDraft>(&draft_);
	}

	auto Session::begin_normal_summon(const flow::CardLocation& card, const domain::NormalSummonType type) noexcept -> bool
	{
		if (submitting() || !std::ranges::contains(summonable_, card))
		{
			return false;
		}
		if (type != domain::NormalSummonType::SUMMON && type != domain::NormalSummonType::SET)
		{
			return false;
		}

		draft_ = NormalSummonDraft
		{
				.type = type,
				.card = card,
				.tributes = {},
				.column = std::nullopt,
				.candidates = {},
				.columns = {},
		};
		refresh_normal_summon_choices(std::get<NormalSummonDraft>(draft_));

		return true;
	}

	auto Session::toggle_tribute(const flow::CardLocation& card) noexcept -> bool
	{
		auto* draft = std::get_if<NormalSummonDraft>(&draft_);
		if (submitting() || !draft)
		{
			return false;
		}

		auto& selected = draft->tributes;
		if (const auto found = std::ranges::find(selected, card);
			found != selected.end())
		{
			selected.erase(found);
		}
		else if (std::ranges::contains(draft->candidates, card))
		{
			selected.push_back(card);
		}
		else
		{
			return false;
		}

		draft->column.reset();
		refresh_normal_summon_choices(*draft);

		return true;
	}

	auto Session::select_column(const domain::FieldColumn column) noexcept -> bool
	{
		if (submitting())
		{
			return false;
		}

		if (auto* normal = std::get_if<NormalSummonDraft>(&draft_);
			normal && std::ranges::contains(normal->columns, column))
		{
			normal->column = column;
			return true;
		}

		return select_destination(domain::MonsterLocation{column});
	}

	auto Session::undo() noexcept -> bool
	{
		if (submitting())
		{
			return false;
		}

		if (auto* normal = std::get_if<NormalSummonDraft>(&draft_))
		{
			if (normal->column)
			{
				normal->column.reset();
			}
			else if (!normal->tributes.empty())
			{
				normal->tributes.pop_back();
				refresh_normal_summon_choices(*normal);
			}
			else
			{
				return cancel();
			}

			return true;
		}

		auto* special = std::get_if<SpecialSummonDraft>(&draft_);
		if (!special || !special->route)
		{
			return cancel();
		}
		if (special->position && !std::holds_alternative<execution::LinkRequirement>(special->routes[*special->route].requirement))
		{
			special->position.reset();
			return true;
		}

		if (!special->destination.has_value())
		{
			if (!special->selected.empty())
			{
				special->selected.pop_back();
			}
			else if (special->routes.size() > 1)
			{
				special->route.reset();
			}
			else
			{
				return cancel();
			}
		}

		refresh_special_summon_choices(*special);

		return true;
	}

	auto Session::cancel() noexcept -> bool
	{
		if (submitting() || std::holds_alternative<EmptyDraft>(draft_))
		{
			return false;
		}

		draft_ = EmptyDraft{};
		return true;
	}

	auto Session::confirm() noexcept -> std::optional<ActionRequest>
	{
		if (submitting())
		{
			return std::nullopt;
		}

		if (const auto* normal = normal_summon_draft(); normal && normal->column)
		{
			return submit(flow::action::NormalSummon
				{
						.card = normal->card,
						.column = *normal->column,
						.tributes = normal->tributes,
						.type = normal->type,
				}
			);
		}

		const auto* special = special_summon_draft();
		if (!special || !special->position)
		{
			return std::nullopt;
		}

		const auto& route = special->routes[*special->route];
		flow::action::SpecialSummon action
		{
				.card = special->card,
				.route = route.route,
				.parameters = {},
				.player = domain::RelativePlayer::SELF,
				.placement = domain::make_placement(*special->destination, *special->position),
		};

		if (std::holds_alternative<execution::SynchroRequirement>(route.requirement))
		{
			const auto& selected = special->selected;
			action.parameters = flow::action::SpecialSummon::synchro_materials_type
			{
					.tuner = selected.front(),
					.non_tuners = {selected.begin() + 1, selected.end()}
			};
		}
		else if (std::holds_alternative<execution::XyzRequirement>(route.requirement))
		{
			action.parameters = flow::action::SpecialSummon::xyz_materials_type
			{
					.cards = special->selected
			};
		}
		else if (std::holds_alternative<execution::LinkRequirement>(route.requirement))
		{
			action.parameters = flow::action::SpecialSummon::link_materials_type
			{
					.cards = special->selected
			};
		}
		else if (std::holds_alternative<flow::SpecialSummonRouteView::HandSelection>(route.requirement))
		{
			action.parameters = flow::action::SpecialSummon::inputs_type
			{
					.groups = {special->selected}
			};
		}

		return submit(std::move(action));
	}

	auto Session::resolve(const request_id_type request, const result_type& result) noexcept -> bool
	{
		if (submitting_ != request)
		{
			return false;
		}

		submitting_.reset();
		if (result)
		{
			// 接受与局面更新可能先后到达,不能在原轮次再次提交
			draft_ = EmptyDraft{};
			choices_.clear();
			summonable_.clear();
			special_summonable_.clear();
		}

		return true;
	}
}
