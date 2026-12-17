project(cg-tests-new)

add_executable(
	${PROJECT_NAME}

	${CMAKE_CURRENT_SOURCE_DIR}/main.cpp

	${CMAKE_CURRENT_SOURCE_DIR}/state_layer.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/dsl.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/script_registry.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/interpreter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/dry_run.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/flow.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/match.cpp
)

target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE

	CG_CARDS_DIR="${CMAKE_SOURCE_DIR}/cards"
	CG_CARDS_NEW_DIR="${CMAKE_SOURCE_DIR}/cards-new"
	CG_TEST_CARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/cards"
	CG_TEST_CONFIG_DIR="${CMAKE_SOURCE_DIR}/configs"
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
	
	cg-core-new
	doctest::doctest
)
