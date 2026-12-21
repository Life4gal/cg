project(cg-client-host)

find_package(Boost CONFIG REQUIRED COMPONENTS asio beast)

add_executable(
	${PROJECT_NAME}

	host.hpp
	host.cpp
	page.cpp
	transport.cpp
	main.cpp
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_options(${PROJECT_NAME} PRIVATE ${CG_COMPILE_FLAGS})

if(MSVC)
	target_compile_options(${PROJECT_NAME} PRIVATE /bigobj)
	target_compile_definitions(${PROJECT_NAME} PRIVATE _WIN32_WINNT=0x0A00 BOOST_ALL_NO_LIB)
endif()

target_link_libraries(
	${PROJECT_NAME}

	PRIVATE
	cg-client
	cg-protocol
	Boost::asio
	Boost::beast
	nlohmann_json::nlohmann_json
)
