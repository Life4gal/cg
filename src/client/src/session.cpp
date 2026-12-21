#include <cg/client/session.hpp>

#include <algorithm>

#include <cg/client/normal_summon.hpp>

namespace cg::client
{
	auto Session::refresh_choices() noexcept -> void
	{
		const auto& requirements = current_->actions->normal_summons[*draft_->card.index];

		SummonField{current_->view}.choices(requirements, *draft_);
	}

	Session::Session(const session_type session, const domain::Player player) noexcept
		: session_{session},
		  player_{player} {}

	auto Session::apply(service::PlayerUpdate update) noexcept -> bool
	{
		const auto& view = update.view;
		if (view.viewer != player_ || !view.initialized)
		{
			return false;
		}

		if (update.pending && *update.pending)
		{
			if (const auto& decision = **update.pending;
				decision.id.session != session_ || decision.player != player_ || update.status != flow::SessionStatus::WAITING)
			{
				return false;
			}
		}

		cards_type cards{};
		if (const auto& actions = update.actions)
		{
			if (actions->session != session_ || update.status != flow::SessionStatus::IDLE || view.turn_player != player_ || view.outcome || !update.pending)
			{
				return false;
			}

			// 已离开的轮次不能重开,重复同步同一轮时保留当前编辑或提交状态
			if (last_revision_ && actions->revision <= *last_revision_)
			{
				if (actions->revision != *last_revision_ || current_->actions != actions)
				{
					return false;
				}
				current_->view.disclosures = std::move(update.view.disclosures);

				return true;
			}

			if (actions->normal_summon_remaining && domain::is_main_phase(view.phase))
			{
				const auto own_hand = [this](const flow::PlayerView::Zone& zone) noexcept -> bool
				{
					return zone.player == player_ && zone.zone == domain::Zone::HAND;
				};
				if (const auto hand = std::ranges::find_if(view.zones, own_hand);
					hand == view.zones.end() || hand->count != hand->cards.size() || hand->cards.size() != actions->normal_summons.size())
				{
					return false;
				}

				cards = SummonField{view}.summonable(*actions);
			}

			last_revision_ = actions->revision;
		}

		current_ = std::move(update);
		summonable_ = std::move(cards);
		draft_.reset();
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

	auto Session::should_advance(const std::span<const flow::PlayerActionView> available) const noexcept -> bool
	{
		if (
			!current_.has_value() ||
			!current_->actions.has_value() ||
			available.size() != 1 ||
			!summonable_.empty() ||
			submitting()
		)
		{
			return false;
		}

		const auto phase = current_->view.phase;
		const auto& choice = available.front();

		return
				(

					phase == domain::Phase::DRAW ||
					phase == domain::Phase::STANDBY ||
					phase == domain::Phase::END
				) &&
				choice.player == player_ &&
				choice.candidates.size() == 1 &&
				choice.id == flow::CatalogId{.session = session_, .revision = current_->actions->revision, .action = flow::CatalogAction::ADVANCE_PHASE};
	}

	auto Session::summonable() const noexcept -> const cards_type&
	{
		return summonable_;
	}

	auto Session::draft() const noexcept -> const std::optional<SummonDraft>&
	{
		return draft_;
	}

	auto Session::begin_summon(const flow::CardLocation& card, const domain::NormalSummonType type) noexcept -> bool
	{
		if (submitting() || !std::ranges::contains(summonable_, card))
		{
			return false;
		}
		if (type != domain::NormalSummonType::SUMMON && type != domain::NormalSummonType::SET)
		{
			return false;
		}

		draft_ = SummonDraft
		{
				.type = type,
				.card = card,
				.tributes = {},
				.column = std::nullopt,
				.candidates = {},
				.columns = {},
		};
		refresh_choices();

		return true;
	}

	auto Session::toggle_tribute(const flow::CardLocation& card) noexcept -> bool
	{
		if (submitting() || !draft_)
		{
			return false;
		}

		auto& selected = draft_->tributes;
		if (const auto found = std::ranges::find(selected, card);
			found != selected.end())
		{
			selected.erase(found);
		}
		else if (std::ranges::contains(draft_->candidates, card))
		{
			selected.push_back(card);
		}
		else
		{
			return false;
		}

		draft_->column.reset();
		refresh_choices();

		return true;
	}

	auto Session::select_column(const domain::FieldColumn column) noexcept -> bool
	{
		if (submitting() || !draft_ || !std::ranges::contains(draft_->columns, column))
		{
			return false;
		}
		draft_->column = column;

		return true;
	}

	auto Session::undo() noexcept -> bool
	{
		if (submitting() || !draft_)
		{
			return false;
		}

		if (draft_->column)
		{
			draft_->column.reset();
		}
		else if (!draft_->tributes.empty())
		{
			draft_->tributes.pop_back();
			refresh_choices();
		}
		else
		{
			draft_.reset();
		}

		return true;
	}

	auto Session::cancel() noexcept -> bool
	{
		if (submitting() || !draft_)
		{
			return false;
		}

		draft_.reset();
		return true;
	}

	auto Session::confirm() noexcept -> std::optional<SummonRequest>
	{
		if (submitting() || !draft_ || !draft_->column)
		{
			return std::nullopt;
		}

		const auto& actions = *current_->actions;
		const auto kind = draft_->type == domain::NormalSummonType::SET ? flow::CatalogAction::SET_SUMMON : flow::CatalogAction::NORMAL_SUMMON;
		submitting_ = next_request_;
		next_request_ += 1;

		return SummonRequest
		{
				.request = *submitting_,
				.catalog = {.session = session_, .revision = actions.revision, .action = kind},
				.summon = {.card = draft_->card, .column = *draft_->column, .tributes = SummonField{current_->view}.ordered_tributes(*draft_)},
		};
	}

	auto Session::resolve(const request_id_type request, const result_type& result) noexcept -> bool
	{
		if (submitting_ != request || !draft_)
		{
			return false;
		}

		if (result)
		{
			// 接受与局面更新可能先后到达,不能在原轮次再次提交
			draft_.reset();
			summonable_.clear();
		}
		else
		{
			submitting_.reset();
		}

		return true;
	}
}
