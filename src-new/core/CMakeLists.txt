project(cg-core-new)

add_library(
	${PROJECT_NAME} STATIC

	# ===================================
	# STATE
	# ===================================

	src/state/card.cpp
	src/state/zones.cpp
	src/state/field.cpp
	src/state/state.cpp
	src/state/query.cpp
	src/state/modify.cpp

	# ===================================
	# CONTENT
	# ===================================

	src/content/types.cpp
	src/content/vocabulary.cpp
	src/content/card_reader_json.cpp
	src/content/json/statement.cpp
	src/content/json/expression.cpp
	src/content/json/identity.cpp
	src/content/json/summon.cpp
	src/content/json/effect.cpp
	src/content/json/activation.cpp
	src/content/state_registry.cpp
	src/content/script_validation.cpp
	src/content/script_registry.cpp
	src/content/card_set.cpp
	src/content/card_library.cpp

	# ===================================
	# EXECUTION
	# ===================================

	src/execution/value.cpp
	src/execution/event.cpp
	src/execution/frame.cpp
	src/execution/decision_driver.cpp
	src/execution/chain.cpp
	src/execution/card_state_resolver.cpp
	src/execution/normal_summon.cpp
	src/execution/interpreter.cpp
	src/execution/effect_executor.cpp
	src/execution/primitives/handler.cpp
	src/execution/primitives/query.cpp
	src/execution/primitives/selection.cpp
	src/execution/primitives/movement.cpp
	src/execution/primitives/summon.cpp
	src/execution/primitives/chain.cpp
	src/execution/primitives/life.cpp
	src/execution/primitives/state.cpp

	# ===================================
	# FLOW
	# ===================================

	src/flow/handle.cpp
	src/flow/battle.cpp
	src/flow/priority.cpp
	src/flow/turn.cpp
	src/flow/duel.cpp
	src/flow/normal_summon_procedure.cpp
	src/flow/duel_summon.cpp
	src/flow/duel_activation.cpp
	src/flow/duel_chain.cpp
	src/flow/duel_battle.cpp
	src/flow/duel_observation.cpp
	src/flow/duel_snapshot.cpp
	src/flow/duel_catalog.cpp
	src/flow/duel_session.cpp
	src/flow/player_session.cpp
	src/flow/player_view.cpp
	src/flow/match_record.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

	# ===================================
	# UTILITY
	# ===================================

	include/cg/utility/enum.hpp
	include/cg/utility/flag.hpp
	include/cg/utility/functional.hpp
	include/cg/utility/opacity.hpp
	include/cg/utility/type_list.hpp
	include/cg/utility/variant.hpp
	include/cg/utility/hash.hpp
	include/cg/utility/inline_vector.hpp
	include/cg/utility/scoped_value.hpp

	# ===================================
	# DOMAIN
	# ===================================

	include/cg/domain/card.hpp
	include/cg/domain/effect.hpp
	include/cg/domain/reason.hpp
	include/cg/domain/phase.hpp
	include/cg/domain/timing.hpp
	include/cg/domain/event.hpp
	include/cg/domain/field.hpp
	include/cg/domain/player.hpp
	include/cg/domain/summon.hpp
	include/cg/domain/win.hpp
	include/cg/domain/reject_reason.hpp
	include/cg/domain/selection_context.hpp

	# ===================================
	# STATE
	# ===================================

	include/cg/state/slot.hpp
	include/cg/state/card.hpp
	include/cg/state/zones.hpp
	include/cg/state/field.hpp
	include/cg/state/state.hpp
	include/cg/state/query.hpp
	include/cg/state/modify.hpp

	# ===================================
	# DSL
	# ===================================

	include/cg/dsl/archetype.hpp
	include/cg/dsl/identity.hpp
	include/cg/dsl/state.hpp
	include/cg/dsl/types.hpp
	include/cg/dsl/expression.hpp
	include/cg/dsl/expression_names.hpp
	include/cg/dsl/statement.hpp
	include/cg/dsl/trigger.hpp
	include/cg/dsl/effect_ref.hpp
	include/cg/dsl/effect.hpp
	include/cg/dsl/summon_procedure.hpp
	include/cg/dsl/card_script.hpp
	include/cg/dsl/vocabulary.hpp

	# ===================================
	# CONTENT
	# ===================================

	include/cg/content/types.hpp
	include/cg/content/vocabulary.hpp
	include/cg/content/card_reader_json.hpp
	include/cg/content/json/keys.hpp
	include/cg/content/state_registry.hpp
	include/cg/content/script_validation.hpp
	include/cg/content/script_registry.hpp
	include/cg/content/card_set.hpp
	include/cg/content/card_library.hpp
	include/cg/content/environment.hpp

	# ===================================
	# EXECUTION
	# ===================================

	include/cg/execution/value.hpp
	include/cg/execution/effect_source.hpp
	include/cg/execution/disclosure.hpp
	include/cg/execution/effect.hpp
	include/cg/execution/event.hpp
	include/cg/execution/action.hpp
	include/cg/execution/frame.hpp
	include/cg/execution/decision.hpp
	include/cg/execution/decision_driver.hpp
	include/cg/execution/task.hpp
	include/cg/execution/context.hpp
	include/cg/execution/chain.hpp
	include/cg/execution/card_state_resolver.hpp
	include/cg/execution/normal_summon.hpp
	include/cg/execution/resolution.hpp
	include/cg/execution/handler.hpp
	include/cg/execution/interpreter.hpp
	include/cg/execution/effect_executor.hpp

	# ===================================
	# FLOW
	# ===================================

	include/cg/flow/detail/session.hpp

	include/cg/flow/outcome.hpp
	include/cg/flow/rejection.hpp
	include/cg/flow/handle.hpp
	include/cg/flow/battle.hpp
	include/cg/flow/priority.hpp
	include/cg/flow/turn.hpp
	include/cg/flow/catalog.hpp
	include/cg/flow/snapshot.hpp
	include/cg/flow/observation.hpp
	include/cg/flow/duel_config.hpp
	include/cg/flow/normal_summon_procedure.hpp
	include/cg/flow/duel.hpp
	include/cg/flow/input_id.hpp
	include/cg/flow/decision_request.hpp
	include/cg/flow/player_options.hpp
	include/cg/flow/duel_session.hpp
	include/cg/flow/player_session.hpp
	include/cg/flow/player_view.hpp
	include/cg/flow/match_record.hpp
)

target_include_directories(
	${PROJECT_NAME} PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
	$<INSTALL_INTERFACE:include>
)

target_compile_options(
	${PROJECT_NAME}

	PRIVATE
	${CG_COMPILE_FLAGS}
)

target_compile_features(
	${PROJECT_NAME}

	PUBLIC
	cxx_std_23
)

target_link_libraries(
	${PROJECT_NAME}

	PUBLIC
	magic_enum::magic_enum
	nlohmann_json::nlohmann_json

	PRIVATE
	libassert::assert
)
