#include "host.hpp"

#include <algorithm>
#include <array>
#include <format>

#include <cg/protocol/player_json.hpp>

namespace cg::host
{
	namespace
	{
		constexpr std::array remote_actions
		{
				flow::CatalogAction::ADVANCE_PHASE,
				flow::CatalogAction::FLIP_SUMMON,
				flow::CatalogAction::CHANGE_POSITION,
				flow::CatalogAction::ACTIVATE,
				flow::CatalogAction::SET_SPELL_TRAP,
				flow::CatalogAction::DECLARE_ATTACK,
		};

		[[nodiscard]] auto rejection(const service::PlayerError& error) noexcept -> std::string
		{
			const auto reason = std::visit(
				[](const auto& value)
				{
					return protocol::name(value);
				},
				error
			);

			return std::format("操作被拒绝: {}", reason);
		}
	}

	auto Host::receive(protocol::Output output) noexcept(false) -> void
	{
		if (const auto* error = std::get_if<protocol::Error>(&output))
		{
			throw std::runtime_error{std::format("对局协议错误 :{}", error->reason)};
		}

		if (std::holds_alternative<protocol::Closed>(output))
		{
			link_ = Link::CLOSED;
			notice_ = "房间已关闭";
			return;
		}

		if (const auto* seat = std::get_if<protocol::Bound>(&output))
		{
			if (link_ != Link::CONNECTING || seat->session != config_.session || seat->player != config_.player || seat->sequence < sequence_)
			{
				throw std::runtime_error{"对局席位或投递位置不匹配"};
			}

			link_ = seat->sequence ? Link::SYNCING : Link::READY;
			sequence_ = std::max(sequence_, seat->acknowledged);
			notice_ = link_ == Link::SYNCING ? "正在恢复对局…" : "等待对方入席…";
			publish();

			return;
		}

		if (link_ == Link::CONNECTING)
		{
			throw std::runtime_error{"对局席位尚未绑定"};
		}

		if (auto* update = std::get_if<protocol::Update>(&output))
		{
			apply(std::move(*update));
			return;
		}

		if (auto* options = std::get_if<protocol::Options>(&output))
		{
			const auto query = queries_.extract(options->request);
			if (query.empty())
			{
				return;
			}

			if (auto& view = options->view)
			{
				if (const auto& actions = *session_.current()->actions;
					view->player != config_.player ||
					view->id != flow::CatalogId{.session = config_.session, .revision = actions.revision, .action = query.mapped()}
				)
				{
					throw std::runtime_error{"候选与当前操作轮次不匹配"};
				}

				catalogs_.push_back(*std::move(view));
			}
			if (queries_.empty())
			{
				respond();
			}

			return;
		}

		const auto& result = std::get<protocol::Result>(output);
		if (queries_.contains(result.request))
		{
			// 查询失败时不能依据残缺目录自动推进,换线同步后重新获取
			throw boost::system::system_error{boost::asio::error::try_again};
		}
		if (result.request != submission_)
		{
			return;
		}
		if (summon_request_)
		{
			std::ignore = session_.resolve(*summon_request_, result.outcome);
			summon_request_.reset();
		}
		if (!result.outcome)
		{
			submission_.reset();
			placement_.reset();
			notice_ = rejection(result.outcome.error());
			publish();
		}
	}

	auto Host::apply(protocol::Update update) noexcept(false) -> void
	{
		const auto sync = update.kind == protocol::Update::Kind::SYNC;
		auto& message = update.message;

		if (
			update.session != config_.session ||
			message.update.view.viewer != config_.player ||
			(
				sync && (link_ != Link::SYNCING || message.sequence != sequence_)
			) ||
			(!sync && message.sequence > sequence_ + 1)
		)
		{
			throw std::runtime_error{"对局更新顺序错误"};
		}

		if (!sync && message.sequence <= sequence_)
		{
			// 已应用但确认可能丢失,原展示仍需等待页面确认
			if (message.sequence == sequence_ && showing_)
			{
				awaiting_ack_ = true;
				publish();
			}
			else
			{
				send(protocol::Acknowledge{message.sequence});
			}
			return;
		}

		if (!session_.apply(std::move(message.update)))
		{
			throw std::runtime_error{"无法应用本席更新"};
		}

		if (const auto* question = session_.pending();
			!question || !std::holds_alternative<flow::PlayerDecisionView::MonsterPositionDecision>(question->payload))
		{
			placement_.reset();
		}

		// 同轮同步说明断线前的提交未推进,保留草稿交给玩家重试
		if (sync && summon_request_ && session_.submitting())
		{
			std::ignore = session_.resolve(*summon_request_, std::unexpected{service::PlayerError{service::Disconnected{}}});
		}

		submission_.reset();
		summon_request_.reset();
		queries_.clear();
		catalogs_.clear();
		sequence_ = message.sequence;
		awaiting_ack_ = !sync;
		showing_ = !session_.current()->view.disclosures.empty();
		if (sync)
		{
			link_ = Link::READY;
		}
		notice_ = link_ == Link::SYNCING ? "正在恢复对局…" : "";
		if (showing_)
		{
			publish();
			return;
		}
		acknowledge();
	}

	auto Host::acknowledge() noexcept(false) -> void
	{
		if (awaiting_ack_)
		{
			send(protocol::Acknowledge{sequence_});
			awaiting_ack_ = false;
		}
		if (link_ != Link::READY)
		{
			return;
		}
		if (session_.current()->actions)
		{
			request_options();
		}
		else
		{
			respond();
		}
	}

	auto Host::request_options() noexcept(false) -> void
	{
		for (const auto action: remote_actions)
		{
			const auto id = next_request_;
			next_request_ += 1;
			queries_.emplace(id, action);

			send(protocol::Request{.id = id, .payload = protocol::Expand{action}});
		}
	}

	auto Host::submit(protocol::Request::payload_type input) noexcept(false) -> void
	{
		submission_ = next_request_;
		next_request_ += 1;

		send(protocol::Request{.id = *submission_, .payload = std::move(input)});
	}

	auto Host::respond() noexcept(false) -> void
	{
		if (!page_)
		{
			return;
		}

		if (!locked() && notice_.empty())
		{
			if (session_.should_pass(timing_))
			{
				submit(protocol::Reply{.decision = session_.pending()->id, .indices = {}});
			}
			else if (session_.should_advance(catalogs_))
			{
				submit(protocol::Start{.catalog = catalogs_.front().id, .input = 0uz});
			}
		}

		publish();
	}

	Host::Host(boost::asio::io_context& context, Config config) noexcept
		: config_{std::move(config)},
		  context_{context},
		  session_{config_.session, config_.player},
		  timing_{client::Timing::AUTO},
		  link_{Link::INITIAL},
		  sequence_{0},
		  showing_{false},
		  awaiting_ack_{false},
		  frame_{0},
		  next_request_{1} {}
}
