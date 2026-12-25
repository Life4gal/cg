project(cg-network-tests)

add_executable(
	${PROJECT_NAME}

	../main.cpp
	protocol.cpp
	server.cpp
)

target_compile_options(
	${PROJECT_NAME}

	PRIVATE
	${CG_COMPILE_FLAGS}
)

target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE

	CG_TEST_CARDS_DIR="${CMAKE_SOURCE_DIR}/tests/cards"
)

target_link_libraries(
	${PROJECT_NAME}
	PRIVATE
	cg-network
	cg-protocol
	cg-client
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
	add_dependencies(cg-network-tests cg-server cg-client-host)
	add_test(
		NAME client_host
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/host.mjs" $<TARGET_FILE:cg-server> $<TARGET_FILE:cg-client-host> "${CMAKE_SOURCE_DIR}/tests/cards"
	)
	add_test(
		NAME websocket_match
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/match.mjs" $<TARGET_FILE:cg-server> "${CMAKE_SOURCE_DIR}/tests/cards"
	)
	add_test(
		NAME websocket_trigger
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/trigger.mjs" $<TARGET_FILE:cg-server> "${CMAKE_SOURCE_DIR}/cards"
	)
	add_test(
		NAME websocket_synchro
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/synchro.mjs" $<TARGET_FILE:cg-server> $<TARGET_FILE:cg-client-host> "${CMAKE_SOURCE_DIR}/tests/cards"
	)
	add_test(
		NAME websocket_formula
		COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/synchro.mjs" $<TARGET_FILE:cg-server> $<TARGET_FILE:cg-client-host> "${CMAKE_SOURCE_DIR}/tests/cards" formula
	)
	set_tests_properties(client_host websocket_match websocket_trigger websocket_synchro websocket_formula PROPERTIES TIMEOUT 30)
	if(WIN32)
		add_dependencies(cg-network-tests cg-web)
		add_test(
			NAME web_launch
			COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/web.mjs" $<TARGET_FILE:cg-web>
		)
		set_tests_properties(web_launch PROPERTIES TIMEOUT 30)
		foreach(scenario IN ITEMS special synchro formula infinity link ip wonder)
			add_test(
				NAME web_${scenario}
				COMMAND "${CG_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/web.mjs" $<TARGET_FILE:cg-web> ${scenario}
			)
			set_tests_properties(web_${scenario} PROPERTIES TIMEOUT 30)
		endforeach()
	endif()
else()
	message(STATUS "Node.js 22+ required for websocket_match and websocket_trigger")
endif()
