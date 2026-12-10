# ---------------------------------------------------------------------------
# Author:        David Gilinsky
# File:          CMakeLists.txt
# Purpose:       Top-level CMake build: targets, options, and tests.
# Created:       2026-12-10
# Last Modified: 2026-12-10
# Version:       0.1.0
# License:       GPL-3.0-or-later
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.16)

project(Objectica
    VERSION 0.1.0
    DESCRIPTION "Detection and measurement of solar system objects for the Minor Planet Center"
    HOMEPAGE_URL "https://github.com/DavidGilinsky/Objectica"
    LANGUAGES C CXX)

# ---- Language standards ----
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Install as a self-contained bundle under one prefix, as the sibling
# projects do. An explicit -DCMAKE_INSTALL_PREFIX wins.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/usr/local/objectica" CACHE PATH
        "Install prefix (self-contained bundle)" FORCE)
endif()

option(OBJ_BUILD_TESTS "Build unit tests" ON)

find_package(Threads REQUIRED)

# ---- Shared warning flags ----
add_library(obj_warnings INTERFACE)
target_compile_options(obj_warnings INTERFACE
    $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wall;-Wextra;-Wpedantic>)

# ---- Generated version header ----
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/include/objectica/version.hpp.in
    ${CMAKE_CURRENT_BINARY_DIR}/generated/objectica/version.hpp
    @ONLY)

# ---- Vendored header-only libraries (see third_party/README.md) ----
# SYSTEM keeps their warnings out of our build. Nothing links these yet; the
# targets exist so the first library that needs one only has to name it.
add_library(obj_httplib INTERFACE)
target_include_directories(obj_httplib SYSTEM INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib)
add_library(obj_json INTERFACE)
target_include_directories(obj_json SYSTEM INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann)

# ---- Core library ----
# What every other library needs: build information today; configuration and
# logging arrive with the first library that uses them.
add_library(obj_core STATIC
    src/core/build_info.cpp)
target_include_directories(obj_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(obj_core PRIVATE
    OBJ_BUILD_TYPE="$<CONFIG>")
target_link_libraries(obj_core PUBLIC obj_warnings Threads::Threads)

# ---- Command-line program ----
add_executable(objectica src/cli/objectica.cpp)
target_link_libraries(objectica PRIVATE obj_core)

install(TARGETS objectica RUNTIME DESTINATION bin)

# ---- Tests ----
if(OBJ_BUILD_TESTS)
    enable_testing()

    add_executable(build_info_test tests/build_info_test.cpp)
    target_include_directories(build_info_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(build_info_test PRIVATE obj_core)
    add_test(NAME build_info_test COMMAND build_info_test)

    # The vendored headers must at least compile under our flags.
    add_executable(third_party_test tests/third_party_test.cpp)
    target_include_directories(third_party_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(third_party_test PRIVATE
        obj_warnings obj_httplib obj_json Threads::Threads)
    add_test(NAME third_party_test COMMAND third_party_test)

    # The program itself, run as a user would run it.
    add_test(NAME cli_version COMMAND objectica --version)
    set_tests_properties(cli_version PROPERTIES
        PASS_REGULAR_EXPRESSION "^objectica ${PROJECT_VERSION}\n$")
    add_test(NAME cli_help COMMAND objectica --help)
    set_tests_properties(cli_help PROPERTIES
        PASS_REGULAR_EXPRESSION "Usage: ")
    add_test(NAME cli_info COMMAND objectica info)
    set_tests_properties(cli_info PROPERTIES
        PASS_REGULAR_EXPRESSION "version +${PROJECT_VERSION}")
    add_test(NAME cli_no_command COMMAND objectica)
    set_tests_properties(cli_no_command PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_unknown_command COMMAND objectica no-such-command)
    set_tests_properties(cli_unknown_command PROPERTIES WILL_FAIL TRUE)
endif()
