cmake_minimum_required(VERSION 3.25)

# set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
set(VCPKG_ROOT "C:/workspace/vcpkg")
set(CMAKE_TOOLCHAIN_FILE "${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")

set(
	CG_MAJOR_VERSION
	1
	CACHE STRING
	"CardGame major version"
)
set(
	CG_MINOR_VERSION
	0
	CACHE STRING
	"CardGame minor version"
)
set(
	CG_PATCH_VERSION
	0
	CACHE STRING
	"CardGame patch version"
)
set(
	CG_VERSION
	"${CG_MAJOR_VERSION}.${CG_MINOR_VERSION}.${CG_PATCH_VERSION}"
	CACHE STRING
	"CardGame version"
)

project(
	cg
	VERSION ${CG_VERSION}
	DESCRIPTION "CardGame"
	HOMEPAGE_URL "https://github.com/Life4gal/cg"
	LANGUAGES CXX
)

# ===================================================================================================
# DEFINES

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/defines.cmake)

# ===================================================================================================
# DEPENDENCIES

# =================
# PUBLIC
# =================

# magic_enum
find_package(magic_enum CONFIG REQUIRED)
# nlohmann/json
find_package(nlohmann_json CONFIG REQUIRED)

# =================
# PRIVATE
# =================

# libassert
find_package(libassert CONFIG REQUIRED)

# =================
# TEST
# =================

# doctest
find_package(doctest CONFIG REQUIRED)

# ===================================================================================================
# LIBRARY

add_subdirectory(src-new)

# ===================================================================================================
# TEST

add_subdirectory(tests-new)

# ===================================================================================================
# EXECUTABLE

add_subdirectory(app-new)
