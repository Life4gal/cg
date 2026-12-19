project(cg-network-tests-new)

add_executable(
	${PROJECT_NAME}

	../main.cpp
	protocol.cpp
	server.cpp
)

# 访问私有头文件
target_include_directories(
	${PROJECT_NAME}
	PRIVATE
	$<TARGET_PROPERTY:cg-network-new,INCLUDE_DIRECTORIES>
)

target_compile_options(
	${PROJECT_NAME}

	PRIVATE
	${CG_COMPILE_FLAGS}
)

target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE

	CG_TEST_CARDS_DIR="${CMAKE_SOURCE_DIR}/tests-new/cards"
)

target_link_libraries(
	${PROJECT_NAME}
	PRIVATE
	cg-network-new
	doctest::doctest
	nlohmann_json::nlohmann_json
)

enable_testing()
add_test(NAME protocol COMMAND ${PROJECT_NAME} "-tc=network::protocol*")
add_test(NAME server COMMAND ${PROJECT_NAME} "-tc=network::Server*")
set_tests_properties(server PROPERTIES TIMEOUT 15)

find_program(CG_NODE_EXECUTABLE node)
if(CG_NODE_EXECUTABLE)
	execute_process(COMMAND "${CG_NODE_EXECUTABLE}" -p "typeof WebSocket" OUTPUT_VARIABLE CG_NODE_WEBSOCKET OUTPUT_STRIP_TRAILING_WHITESPACE)
endif()
if(CG_NODE_WEBSOCKET STREQUAL "function")
	add_dependencies(cg-network-tests-new cg-server-new)
	add_test(
		NAME websocket_match
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/match.mjs" $<TARGET_FILE:cg-server-new> "${CMAKE_SOURCE_DIR}/tests-new/cards"
	)
	add_test(
		NAME websocket_trigger
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/trigger.mjs" $<TARGET_FILE:cg-server-new> "${CMAKE_SOURCE_DIR}/cards-new"
	)
	set_tests_properties(websocket_match websocket_trigger PROPERTIES TIMEOUT 30)
	if(WIN32)
		add_dependencies(cg-network-tests-new cg-web-new)
		add_test(
			NAME web_launch
			COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/web.mjs" $<TARGET_FILE:cg-web-new>
		)
		set_tests_properties(web_launch PROPERTIES TIMEOUT 30)
	endif()
else()
	message(STATUS "Node.js 22+ required for websocket_match and websocket_trigger")
endif()
