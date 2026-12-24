project(cg-tests)

add_executable(
	${PROJECT_NAME}

	${CMAKE_CURRENT_SOURCE_DIR}/main.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/state_layer.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/dsl.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/script_registry.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/execution/fixture.hpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/interpreter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/effects.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/movement.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/summon.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/chain.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/activation.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/execution/card_state.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/dry_run.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/flow/fixture.hpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/session_checks.hpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/turn.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/summon.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/synchro.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/xyz.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/link.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/activation.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/chain.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/trigger.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/battle.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/attack_replay.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/snapshot.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/outcome.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/graveyard.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/session.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/player_view.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow/deck_search.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/service/match_driver.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/service/match_room.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/client/session.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/match.cpp
)

target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE

	CG_CARDS_DIR="${CMAKE_SOURCE_DIR}/cards"
	CG_TEST_CARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/cards"
)

target_compile_options(
	${PROJECT_NAME}
	PUBLIC

	${CG_COMPILE_FLAGS}
)

target_compile_features(
	${PROJECT_NAME}
	PRIVATE
	cxx_std_23
)

target_link_libraries(
	${PROJECT_NAME}
	PRIVATE

	cg-engine
	cg-service
	cg-client
	doctest::doctest
)

add_subdirectory(network)
