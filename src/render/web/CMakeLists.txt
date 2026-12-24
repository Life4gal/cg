project(cg-web)

find_program(CG_NODE_EXECUTABLE node)
if(NOT CG_NODE_EXECUTABLE)
	message(STATUS "Node.js is required for cg-web")
	return()
endif()

add_executable(
	${PROJECT_NAME}

	main.cpp
	serve.mjs
	scenarios.mjs
	client.mjs
	arena.mjs
	index.html
	arena.css
)

add_dependencies(${PROJECT_NAME} cg-server cg-client-host)
target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_options(${PROJECT_NAME} PRIVATE ${CG_COMPILE_FLAGS})
target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE

	CG_NODE_EXECUTABLE="${CG_NODE_EXECUTABLE}"
	CG_WEB_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/serve.mjs"
	CG_CLIENT_HOST_EXECUTABLE="$<TARGET_FILE:cg-client-host>"
	CG_SERVER_EXECUTABLE="$<TARGET_FILE:cg-server>"
)
