project(cg-network-new)

find_package(Boost CONFIG REQUIRED COMPONENTS asio beast)

add_library(
	${PROJECT_NAME} STATIC

	src/server.cpp
	src/room_runtime.cpp
	src/websocket_connection.cpp
	src/protocol/decode.cpp
	src/protocol/encode.cpp
	src/protocol/player_view.cpp
	src/protocol/player_options.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

	include/cg/network/server.hpp
)

target_sources(
	${PROJECT_NAME} PRIVATE
	FILE_SET private_headers
	TYPE HEADERS
	BASE_DIRS include-private
	FILES

	include-private/cg/network/room_runtime.hpp
	include-private/cg/network/websocket_connection.hpp
	include-private/cg/network/protocol/message.hpp
	include-private/cg/network/protocol/fields.hpp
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

if(MSVC)
	target_compile_options(${PROJECT_NAME} PRIVATE /bigobj)
	target_compile_definitions(${PROJECT_NAME} PRIVATE _WIN32_WINNT=0x0A00 BOOST_ALL_NO_LIB)
endif(MSVC)

target_link_libraries(
	${PROJECT_NAME}

	PUBLIC
	cg-service-new

	PRIVATE
	Boost::asio
	Boost::beast
	nlohmann_json::nlohmann_json
)
