#include "host.hpp"

#include <algorithm>
#include <array>
#include <format>

#include <cg/protocol/player_json.hpp>

namespace cg::host
{
	namespace
	{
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

		const auto& result = std::get<protocol::Result>(output);
		if (result.request != submission_)
		{
			return;
		}

		if (action_request_)
		{
			std::ignore = session_.resolve(*action_request_, result.outcome);
			action_request_.reset();
		}

		if (!result.outcome)
		{
			submission_.reset();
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

		// 只为刚答过选区的同一张卡保留预览,相同表示题重发时继续显示
		if (placement_preview_.has_value())
		{
			const auto* question = session_.pending();
			const auto* position = question ? std::get_if<flow::PlayerDecisionView::MonsterPositionDecision>(&question->payload) : nullptr;
			const auto& previous = placement_preview_->location_question;
			if (
				!position ||
				question->id.session != previous.session ||
				question->id.sequence != previous.sequence + 1 ||
				position->card != placement_preview_->card ||
				session_.current()->view.card_at(placement_preview_->destination)
			)
			{
				placement_preview_.reset();
			}
		}

		// 同轮同步说明断线前的提交未推进,保留草稿交给玩家重试
		if (sync && action_request_ && session_.submitting())
		{
			std::ignore = session_.resolve(*action_request_, std::unexpected{service::PlayerError{service::Disconnected{}}});
		}

		submission_.reset();
		action_request_.reset();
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

		respond();
	}

	auto Host::submit(client::ActionRequest request) noexcept(false) -> void
	{
		action_request_ = request.request;
		submit(protocol::Start{.id = request.id, .action = std::move(request.action)});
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
			else if (session_.should_advance())
			{
				submit(session_.choose(0).value());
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
