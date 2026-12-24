project(cg-client)

add_library(
	${PROJECT_NAME} STATIC

	src/actions.cpp
	src/summon_field.cpp
	src/normal_summon.cpp
	src/special_summon.cpp
	src/session.cpp
)

target_sources(
	${PROJECT_NAME} PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES

	include/cg/client/session.hpp
)

target_sources(
	${PROJECT_NAME} PRIVATE
	FILE_SET private_headers
	TYPE HEADERS
	BASE_DIRS include-private
	FILES

	include-private/cg/client/summon_field.hpp
)

target_compile_options(${PROJECT_NAME} PRIVATE ${CG_COMPILE_FLAGS})
target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_23)
target_link_libraries(${PROJECT_NAME} PUBLIC cg-player)
