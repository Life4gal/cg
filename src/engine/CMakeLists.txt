project(cg-engine)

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
	src/execution/movement.cpp
	src/execution/frame.cpp
	src/execution/decision_driver.cpp
	src/execution/chain.cpp
	src/execution/card_state_resolver.cpp
	src/execution/summon/normal_summon_rules.cpp
	src/execution/summon/extra_summon_rules.cpp
	src/execution/summon/synchro_summon_rules.cpp
	src/execution/summon/xyz_summon_rules.cpp
	src/execution/summon/link_summon_rules.cpp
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
	src/flow/summon/normal_summon_procedure.cpp
	src/flow/summon/special_summon_procedure.cpp
	src/flow/summon/synchro_summon_procedure.cpp
	src/flow/summon/xyz_summon_procedure.cpp
	src/flow/summon/link_summon_procedure.cpp
	src/flow/duel_summon_plan.cpp
	src/flow/duel_summon.cpp
	src/flow/duel_activation.cpp
	src/flow/duel_chain.cpp
	src/flow/duel_battle.cpp
	src/flow/duel_observation.cpp
	src/flow/duel_snapshot.cpp
	src/flow/duel_session.cpp
	src/flow/player_session.cpp
	src/flow/player_summon_routes.cpp
	src/flow/player_action.cpp
	src/flow/player_view_builder.cpp
	src/flow/match_record.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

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
	include/cg/dsl/special_summon.hpp
	include/cg/dsl/trigger.hpp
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
	include/cg/execution/effect.hpp
	include/cg/execution/event.hpp
	include/cg/execution/movement.hpp
	include/cg/execution/action.hpp
	include/cg/execution/frame.hpp
	include/cg/execution/decision.hpp
	include/cg/execution/decision_driver.hpp
	include/cg/execution/task.hpp
	include/cg/execution/context.hpp
	include/cg/execution/chain.hpp
	include/cg/execution/card_state_resolver.hpp
	include/cg/execution/summon/normal_summon_rules.hpp
	include/cg/execution/summon/extra_summon_rules.hpp
	include/cg/execution/summon/synchro_summon_rules.hpp
	include/cg/execution/summon/xyz_summon_rules.hpp
	include/cg/execution/summon/link_summon_rules.hpp
	include/cg/execution/resolution.hpp
	include/cg/execution/handler.hpp
	include/cg/execution/interpreter.hpp
	include/cg/execution/effect_executor.hpp

	# ===================================
	# FLOW
	# ===================================

	include/cg/flow/detail/session.hpp

	include/cg/flow/rejection.hpp
	include/cg/flow/handle.hpp
	include/cg/flow/battle.hpp
	include/cg/flow/priority.hpp
	include/cg/flow/turn.hpp
	include/cg/flow/duel_action.hpp
	include/cg/flow/snapshot.hpp
	include/cg/flow/observation.hpp
	include/cg/flow/duel_config.hpp
	include/cg/flow/summon/summon_plan.hpp
	include/cg/flow/summon/normal_summon_procedure.hpp
	include/cg/flow/summon/special_summon_procedure.hpp
	include/cg/flow/summon/synchro_summon_procedure.hpp
	include/cg/flow/summon/xyz_summon_procedure.hpp
	include/cg/flow/summon/link_summon_procedure.hpp
	include/cg/flow/duel.hpp
	include/cg/flow/decision_request.hpp
	include/cg/flow/duel_session.hpp
	include/cg/flow/player_session.hpp
	include/cg/flow/player_view_builder.hpp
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
	cg-player
	nlohmann_json::nlohmann_json

	PRIVATE
	libassert::assert
)
