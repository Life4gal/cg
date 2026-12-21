project(cg-protocol)

add_library(
	${PROJECT_NAME} STATIC

	src/read_view.cpp
	src/read_options.cpp
	src/decode.cpp
	src/encode.cpp
	src/player_view.cpp
	src/player_options.cpp
	src/client.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

	include/cg/protocol/message.hpp
	include/cg/protocol/player_json.hpp
)

target_sources(
	${PROJECT_NAME} PRIVATE
	FILE_SET private_headers
	TYPE HEADERS
	BASE_DIRS include-private
	FILES

	include-private/cg/protocol/fields.hpp
	include-private/cg/protocol/read.hpp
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

	PRIVATE
	nlohmann_json::nlohmann_json
	libassert::assert
)
