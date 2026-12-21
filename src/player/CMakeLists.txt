project(cg-player)

add_library(${PROJECT_NAME} INTERFACE)

target_sources(
	${PROJECT_NAME} INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
	
	# ===================================
	# FLOW
	# ===================================

	include/cg/flow/action_context.hpp
	include/cg/flow/card_location.hpp
	include/cg/flow/player_action.hpp
	include/cg/flow/input_id.hpp
	include/cg/flow/outcome.hpp
	include/cg/flow/player_options.hpp
	include/cg/flow/player_view.hpp
	include/cg/flow/session_status.hpp

	# ===================================
	# SERVICE
	# ===================================

	include/cg/service/player_message.hpp
	include/cg/service/player_update.hpp
)

target_compile_features(${PROJECT_NAME} INTERFACE cxx_std_23)
target_link_libraries(${PROJECT_NAME} INTERFACE cg-core)
