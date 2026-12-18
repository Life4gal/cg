project(cg-service-new)

add_library(
	${PROJECT_NAME} STATIC

	src/delivery_queue.cpp
	src/match_driver.cpp
	src/match_room.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

	include/cg/service/delivery_queue.hpp
	include/cg/service/match_driver.hpp
	include/cg/service/player_message.hpp
	include/cg/service/match_room.hpp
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
	cg-core-new
)
