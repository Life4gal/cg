#include "host.hpp"

#include <algorithm>
#include <array>

#include <cg/protocol/player_json.hpp>

#include <nlohmann/json.hpp>

namespace cg::host
{
	namespace
	{
		constexpr std::array<std::string_view, 3> timings{"auto", "on", "off"};
	}

	auto Host::locked() const noexcept -> bool
	{
		return link_ != Link::READY || !session_.current() || showing_ || submission_.has_value();
	}

	auto Host::publish() noexcept -> void
	{
		if (!page_)
		{
			return;
		}

		nlohmann::json state
		{
				{"type", "state"}, {"frame", std::to_string(++frame_)}, {"locked", locked()},
				{"timing", timings[std::to_underlying(timing_)]}, {"notice", notice_},
				{"view", nullptr},
				{"pending", nullptr},
				{"draft", nullptr},
				{"options", nlohmann::json::array()},
		};
		if (const auto& current = session_.current())
		{
			state["view"] = current->view;
			state["status"] = protocol::name(current->status);
			if (showing_)
			{
				state["display"] = std::to_string(sequence_);
			}
			else
			{
				state["view"].erase("disclosures");
			}
			if (!current->pending)
			{
				state["pending_error"] = protocol::name(current->pending.error());
			}
		}
		if (!locked())
		{
			if (const auto* question = session_.pending())
			{
				auto& prompt = state["pending"];
				const auto show_materials = [&](const std::string_view kind, const auto& materials, auto location_of) noexcept -> void
				{
					prompt =
					{
							{"kind", kind},
							{"card", materials.card},
							{"selected", session_.materials()},
							{"available", session_.material_choices()},
							{"complete", session_.materials_complete()},
							{"candidates", nlohmann::json::array()}
					};

					if constexpr (requires { materials.selection.required; })
					{
						prompt["required"] = materials.selection.required;
					}
					for (const auto& candidate: materials.selection.requirement.candidates)
					{
						prompt["candidates"].push_back(flow::CardLocation::monster(question->player, location_of(candidate)));
					}
				};

				if (const auto* synchro = session_.synchro_material_question())
				{
					show_materials("synchro_material", *synchro, std::mem_fn(&execution::SynchroCandidate::location));
				}
				else if (const auto* xyz = session_.xyz_material_question())
				{
					show_materials("xyz_material", *xyz, std::identity{});
					prompt["overlay"] = xyz->selection.requirement.overlay;
					prompt["count"] = xyz->selection.requirement.count;
				}
				else if (const auto* link = session_.link_material_question())
				{
					show_materials("link_material", *link, std::identity{});
				}
				else
				{
					prompt = *question;
					prompt.erase("id");
					if (placement_preview_.has_value() && std::holds_alternative<flow::PlayerDecisionView::MonsterPositionDecision>(question->payload))
					{
						prompt["location"] = placement_preview_->destination;
					}
				}
			}
			state["options"] = session_.choices();
			state["summonable"] = session_.normal_summon_candidates();
			state["special_summonable"] = session_.special_summon_candidates();
			if (const auto* draft = session_.normal_summon_draft())
			{
				state["draft"] =
				{
						{"card", draft->card},
						{"tributes", draft->tributes},
						{"candidates", draft->candidates},
						{"columns", draft->columns},
						{"action", draft->type == domain::NormalSummonType::SUMMON ? "normal_summon" : "set_summon"}
				};
			}
			else if (const auto* special = session_.special_summon_draft())
			{
				auto& value = state["draft"];
				value =
				{
						{"action", "special_summon"},
						{"card", special->card},
						{"selected", special->selected},
						{"candidates", special->candidates},
						{"destinations", nlohmann::json::array()},
						{"positions", nlohmann::json::array()},
						{"routes", nlohmann::json::array()}
				};

				const auto method = [](const flow::SpecialSummonRouteView& entry) noexcept -> std::string_view
				{
					if (std::holds_alternative<execution::SynchroRequirement>(entry.requirement))
					{
						return "synchro";
					}
					if (const auto* xyz = std::get_if<execution::XyzRequirement>(&entry.requirement))
					{
						return xyz->overlay ? "xyz_overlay" : "xyz";
					}
					if (std::holds_alternative<execution::LinkRequirement>(entry.requirement))
					{
						return "link";
					}

					return std::holds_alternative<dsl::SummonProcedureRef>(entry.route) ? "rule" : "effect";
				};

				for (const auto& entry: special->routes)
				{
					nlohmann::json route
					{
							{"method", method(entry)}
					};

					// 草稿只包含可完成的路线,尚未选材时,可用首张素材直接确定超量手续
					if (const auto* xyz = std::get_if<execution::XyzRequirement>(&entry.requirement);
						xyz && special->routes.size() > 1 && special->selected.empty())
					{
						route["count"] = xyz->count;
						for (const auto& slot: xyz->candidates)
						{
							route["candidates"].push_back(flow::CardLocation::monster(session_.current()->view.viewer, slot));
						}
					}

					value["routes"].push_back(std::move(route));
				}
				if (special->route)
				{
					const auto& selected = special->routes[*special->route];
					value["method"] = method(selected);

					if (const auto* xyz = std::get_if<execution::XyzRequirement>(&selected.requirement))
					{
						value["count"] = xyz->count;
					}
					else if (const auto* link = std::get_if<execution::LinkRequirement>(&selected.requirement))
					{
						value["min"] = link->min_materials;
						value["max"] = link->max_materials;
						value["rating"] = link->target.size();
					}
				}
				for (const auto& slot: special->destinations)
				{
					value["destinations"].push_back(flow::CardLocation::monster(session_.current()->view.viewer, slot));
				}
				if (special->destination)
				{
					value["destination"] = flow::CardLocation::monster(session_.current()->view.viewer, *special->destination);
					for (const auto position: special->positions)
					{
						value["positions"].push_back(protocol::name(position));
					}
				}
				if (special->position)
				{
					value["position"] = protocol::name(*special->position);
				}
			}
		}

		display(state.dump());
	}

	auto Host::authenticate(const std::string_view text) const noexcept -> bool
	{
		const auto message = nlohmann::json::parse(text, nullptr, false);
		return
				message.is_object() &&
				message.size() == 2 &&
				message.contains("type") &&
				message.at("type") == "attach" &&
				message.contains("token") &&
				message.at("token") == config_.token;
	}

	auto Host::interact(const std::string_view text) noexcept -> void
	{
		try
		{
			const auto message = nlohmann::json::parse(text);
			if (message.at("type") == "shown")
			{
				if (showing_ && message.at("display") == std::to_string(sequence_))
				{
					showing_ = false;
					acknowledge();
				}
				return;
			}

			if (message.at("type") == "intent" && message.at("frame") == std::to_string(frame_) && !locked())
			{
				notice_.clear();
				if (intent(message))
				{
					respond();
					return;
				}

				notice_ = "无效的操作";
			}
		}
		catch (const nlohmann::json::exception&)
		{
			notice_ = "无效的操作";
		}

		publish();
	}

	auto Host::reply(const nlohmann::json& indices, const flow::PlayerDecisionView& question) noexcept(false) -> bool
	{
		if (!indices.is_array())
		{
			return false;
		}

		const auto size = std::visit(
			[this](const auto& decision)
			{
				if constexpr (requires { decision.candidates; })
				{
					return decision.candidates.size();
				}
				else if constexpr (requires { decision.candidates_for(session_.current()->view); })
				{
					return decision.candidates_for(session_.current()->view).size();
				}
				else
				{
					return 0uz;
				}
			},
			question.payload
		);

		protocol::indices_type result;
		for (const auto& index: indices)
		{
			if (!index.is_number_unsigned() || index >= size)
			{
				return false;
			}

			result.push_back(index.get<protocol::index_type>());
		}

		if (const auto* location = std::get_if<flow::PlayerDecisionView::FieldLocationDecision>(&question.payload);
			location && result.size() == 1)
		{
			if (const auto& destination = location->candidates[result.front()];
				destination.monster_slot(question.player))
			{
				placement_preview_ = PlacementPreview{.location_question = question.id, .card = location->card, .destination = destination};
			}
		}

		submit(protocol::Reply{.decision = question.id, .indices = std::move(result)});
		return true;
	}

	auto Host::intent(const nlohmann::json& message) noexcept(false) -> bool
	{
		const auto& kind = message.at("kind");
		if (kind == "timing")
		{
			const auto mode = std::ranges::find(timings, message.at("mode").get<std::string>());
			if (mode == timings.end())
			{
				return false;
			}

			timing_ = static_cast<client::Timing>(mode - timings.begin());
			return true;
		}

		if (const auto* question = session_.pending())
		{
			if (
				session_.synchro_material_question() ||
				session_.xyz_material_question() ||
				session_.link_material_question()
			)
			{
				if (kind == "toggle_material" && message.at("index").is_number_unsigned())
				{
					return session_.toggle_material(message.at("index").get<protocol::index_type>());
				}
				if (kind == "confirm" && session_.materials_complete())
				{
					submit(protocol::Reply{.decision = question->id, .indices = session_.materials()});
					return true;
				}

				return false;
			}

			return kind == "reply" && reply(message.at("indices"), *question);
		}

		if (kind == "cancel")
		{
			return session_.cancel();
		}

		if (kind == "undo")
		{
			return session_.undo();
		}

		const auto confirm = [this]() -> bool
		{
			auto request = session_.confirm();
			if (!request)
			{
				return false;
			}
			submit(*std::move(request));
			return true;
		};
		if (kind == "confirm")
		{
			return session_.special_summon_draft() && confirm();
		}

		const auto& value = message.at("index");
		if (!value.is_number_unsigned())
		{
			return false;
		}

		const auto index = value.get<protocol::index_type>();
		if (const auto* draft = session_.normal_summon_draft())
		{
			if (kind == "toggle_tribute")
			{
				const auto& choices = message.at("selected").get<bool>() ? draft->tributes : draft->candidates;
				return index < choices.size() && session_.toggle_tribute(choices[index]);
			}

			if (kind == "select_column" && index < draft->columns.size() && session_.select_column(draft->columns[index]))
			{
				return confirm();
			}

			return false;
		}
		if (const auto* special = session_.special_summon_draft())
		{
			if (kind == "select_route")
			{
				if (!message.contains("material"))
				{
					return session_.select_route(index);
				}

				// 先校验当前帧中的路线和素材下标,非法选择不能清空原草稿
				if (special->routes.size() < 2 || index >= special->routes.size() || !special->selected.empty())
				{
					return false;
				}

				const auto* xyz = std::get_if<execution::XyzRequirement>(&special->routes[index].requirement);
				const auto& material = message.at("material");
				if (!xyz || !material.is_number_unsigned() || material >= xyz->candidates.size())
				{
					return false;
				}

				const auto& slot = xyz->candidates[material.get<std::size_t>()];
				const auto card = flow::CardLocation::monster(session_.current()->view.viewer, slot);
				return session_.select_route(index) && session_.toggle_input(card);
			}
			if (kind == "toggle_input")
			{
				const auto& choices = message.at("selected").get<bool>() ? special->selected : special->candidates;
				return index < choices.size() && session_.toggle_input(choices[index]);
			}
			if (kind == "select_destination")
			{
				return index < special->destinations.size() && session_.select_destination(special->destinations[index]);
			}
			return kind == "select_position" && index < special->positions.size() && session_.select_position(special->positions[index]);
		}

		if (kind == "begin_special_summon")
		{
			const auto& cards = session_.special_summon_candidates();
			return index < cards.size() && session_.begin_special_summon(cards[index]);
		}

		if (kind == "choose")
		{
			auto request = session_.choose(index);
			if (!request)
			{
				return false;
			}

			submit(*std::move(request));
			return true;
		}

		if (const auto& action = message.at("action").get_ref<const std::string&>();
			kind == "begin_summon" &&
			index < session_.normal_summon_candidates().size() &&
			(action == "normal_summon" || action == "set_summon")
		)
		{
			const auto type = action == "normal_summon" ? domain::NormalSummonType::SUMMON : domain::NormalSummonType::SET;
			return session_.begin_normal_summon(session_.normal_summon_candidates()[index], type);
		}

		return false;
	}
}
