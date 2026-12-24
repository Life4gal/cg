project(cg-core)

add_library(${PROJECT_NAME} INTERFACE)

target_sources(
	${PROJECT_NAME} INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
	
	# ===================================
	# UTILITY
	# ===================================
	
	include/cg/utility/enum.hpp
	include/cg/utility/flag.hpp
	include/cg/utility/functional.hpp
	include/cg/utility/opacity.hpp
	include/cg/utility/type_list.hpp
	include/cg/utility/variant.hpp
	include/cg/utility/hash.hpp
	include/cg/utility/inline_vector.hpp
	include/cg/utility/scoped_value.hpp
	
	# ===================================
	# DOMAIN
	# ===================================

	include/cg/domain/card.hpp
	include/cg/domain/effect.hpp
	include/cg/domain/reason.hpp
	include/cg/domain/phase.hpp
	include/cg/domain/timing.hpp
	include/cg/domain/event.hpp
	include/cg/domain/field.hpp
	include/cg/domain/player.hpp
	include/cg/domain/summon.hpp
	include/cg/domain/win.hpp
	include/cg/domain/reject_reason.hpp
	include/cg/domain/selection_context.hpp
	
	# ===================================
	# DSL
	# ===================================

	include/cg/dsl/effect_ref.hpp
	include/cg/dsl/special_summon_route.hpp
	include/cg/dsl/trigger_source.hpp
	
	# ===================================
	# EXECUTION
	# ===================================

	include/cg/execution/attack_choice.hpp
	include/cg/execution/disclosure.hpp
	include/cg/execution/summon/normal_summon_requirement.hpp
	include/cg/execution/summon/extra_summon_field.hpp
	include/cg/execution/summon/synchro.hpp
	include/cg/execution/summon/xyz.hpp
	include/cg/execution/summon/link.hpp
	include/cg/execution/summon/special_summon_parameters.hpp
)

target_compile_features(${PROJECT_NAME} INTERFACE cxx_std_23)
target_link_libraries(${PROJECT_NAME} INTERFACE magic_enum::magic_enum)
