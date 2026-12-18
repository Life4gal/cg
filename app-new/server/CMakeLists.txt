project(cg-server-new)

add_executable(
	${PROJECT_NAME}

	main.cpp
)

target_compile_options(
	${PROJECT_NAME}

	PRIVATE
	${CG_COMPILE_FLAGS}
)

target_link_libraries(
	${PROJECT_NAME}

	PRIVATE
	cg-network-new
	nlohmann_json::nlohmann_json
)
