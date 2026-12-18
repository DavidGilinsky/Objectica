# ---------------------------------------------------------------------------
# Author:        David Gilinsky
# File:          CMakeLists.txt
# Purpose:       Top-level CMake build: targets, options, and tests.
# Created:       2026-12-10
# Last Modified: 2026-12-12
# Version:       0.1.0
# License:       GPL-3.0-or-later
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.16)

project(Objectica
    VERSION 0.3.0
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
# ASSIST and REBOUND give the precise positions of known objects. Without
# them Objectica still screens the orbit file, and says that precise
# positions are not available in the build.
option(OBJ_WITH_ASSIST
    "Compile in ASSIST and REBOUND (git submodules under third_party/)" ON)

# The MariaDB database behind the review interface (milestone 4). Without
# it the commands that need no database work as before.
option(OBJ_WITH_DB
    "Build the database layer (requires MariaDB Connector/C)" ON)

# HTTPS for the review server, so it can answer machines on the LAN
# (David's decision of 2026-12-18). Without it the server answers this
# machine only, over plain HTTP.
option(OBJ_WITH_TLS
    "Let the review server speak HTTPS (requires OpenSSL)" ON)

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
# The library's TLS classes exist only when this is defined, and it must be
# defined alike in every file that includes it, so it is set here once.
if(OBJ_WITH_TLS)
    find_package(OpenSSL REQUIRED)
    target_compile_definitions(obj_httplib INTERFACE
        CPPHTTPLIB_OPENSSL_SUPPORT)
    target_link_libraries(obj_httplib INTERFACE OpenSSL::SSL
        OpenSSL::Crypto)
endif()
add_library(obj_json INTERFACE)
target_include_directories(obj_json SYSTEM INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann)

# ---- Core library ----
# What every other library needs: build information today; configuration and
# logging arrive with the first library that uses them.
add_library(obj_core STATIC
    src/core/build_info.cpp
    src/core/error_model.cpp
    src/core/parallel.cpp
    src/core/pbkdf2.cpp
    src/core/run_program.cpp
    src/core/sha256.cpp)
target_include_directories(obj_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(obj_core PRIVATE
    OBJ_BUILD_TYPE="$<CONFIG>")
target_link_libraries(obj_core PUBLIC obj_warnings Threads::Threads)

# ---- Frame library ----
# Reading frames and making sense of their headers: FITS input, the dialect
# table, time and angle parsing, and color plane extraction.
find_package(PkgConfig REQUIRED)
pkg_check_modules(CFITSIO REQUIRED IMPORTED_TARGET cfitsio)
message(STATUS "CFITSIO: ${CFITSIO_VERSION}")
# libxml2 reads the XML header of XISF files, and later validates ADES.
pkg_check_modules(LIBXML2 REQUIRED IMPORTED_TARGET libxml-2.0)
pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl)
# The MPC's orbit file is fetched and kept compressed.
find_package(ZLIB REQUIRED)
message(STATUS "libxml2: ${LIBXML2_VERSION}")

add_library(obj_frame STATIC
    src/frame/angle.cpp
    src/frame/bayer.cpp
    src/frame/dialect.cpp
    src/frame/fits_file.cpp
    src/frame/observatory.cpp
    src/frame/png_file.cpp
    src/frame/utc_time.cpp
    src/frame/xisf_file.cpp)
target_include_directories(obj_frame PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/frame)
target_link_libraries(obj_frame
    PUBLIC obj_warnings
    PRIVATE obj_json PkgConfig::CFITSIO PkgConfig::LIBXML2 ZLIB::ZLIB)

# ---- Calibration library ----
# Which masters belong to a light frame, and applying them.
add_library(obj_calib STATIC
    src/calib/bad_pixels.cpp
    src/calib/calibrate.cpp
    src/calib/master.cpp
    src/calib/selection.cpp
    src/calib/sequence.cpp
    src/calib/wbpp_log.cpp)
target_include_directories(obj_calib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/calib)
target_link_libraries(obj_calib PUBLIC obj_core obj_frame PRIVATE obj_json)

# ---- Extraction library ----
# Finding and measuring the sources in a calibrated frame.
add_library(obj_extract STATIC
    src/extract/background.cpp
    src/extract/detection.cpp
    src/extract/find.cpp
    src/extract/fit.cpp
    src/extract/frame_quality.cpp
    src/extract/measure.cpp
    src/extract/profile.cpp
    src/extract/psf_field.cpp)
target_include_directories(obj_extract PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/extract)
target_link_libraries(obj_extract PUBLIC obj_core obj_frame)

# ---- Reference catalog library ----
# Catalog stars for a field, from a cache on disk or a query service.
add_library(obj_catalog STATIC
    src/catalog/catalog_cache.cpp
    src/catalog/catalog_rows.cpp
    src/catalog/gaia_catalog.cpp
    src/catalog/grappa_catalog.cpp
    src/catalog/http_curl.cpp
    src/catalog/reference_catalog.cpp)
target_include_directories(obj_catalog PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/catalog)
target_link_libraries(obj_catalog PUBLIC obj_core obj_frame
    PRIVATE PkgConfig::LIBCURL)

# ---- Plate solving library ----
# Matching a frame's sources to reference stars, and the fit between them.
add_library(obj_solve STATIC
    src/solve/match.cpp
    src/solve/projection.cpp
    src/solve/solve.cpp
    src/solve/wcs_cards.cpp)
target_include_directories(obj_solve PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/solve)
target_link_libraries(obj_solve PUBLIC obj_core obj_extract obj_catalog)

add_library(obj_phot STATIC
    src/phot/known_trail.cpp
    src/phot/sky_sources.cpp
    src/phot/zero_point.cpp)
target_include_directories(obj_phot PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/phot)
target_link_libraries(obj_phot PUBLIC obj_core obj_solve)

# ---- ASSIST and REBOUND (see third_party/README.md) ----
# Pinned as git submodules and compiled here as 2 static C libraries, with
# REBOUND's display, web server and MPI code left out (no SERVER, OPENGL or
# MPI definition) and without this project's warning flags: they are not
# ours to clean. They need the C library and the math library only.
if(OBJ_WITH_ASSIST)
    set(OBJ_REBOUND_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/rebound/src)
    set(OBJ_ASSIST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/assist/src)
    if(NOT EXISTS ${OBJ_REBOUND_DIR}/rebound.h OR
       NOT EXISTS ${OBJ_ASSIST_DIR}/assist.h)
        message(FATAL_ERROR
            "ASSIST and REBOUND are not in third_party/. Fetch them with\n"
            "    git submodule update --init\n"
            "or configure with -DOBJ_WITH_ASSIST=OFF to build without "
            "precise positions of known objects.")
    endif()
    set(OBJ_REBOUND_SOURCES
        binarydiff.c boundary.c collision.c communication_mpi.c
        derivatives.c display.c fmemopen.c frequency_analysis.c glad.c
        gravity.c input.c integrator.c integrator_bs.c integrator_eos.c
        integrator_ias15.c integrator_janus.c integrator_leapfrog.c
        integrator_mercurius.c integrator_saba.c integrator_sei.c
        integrator_trace.c integrator_whfast.c integrator_whfast512.c
        output.c particle.c rebound.c rotations.c server.c
        simulationarchive.c tools.c transformations.c tree.c)
    list(TRANSFORM OBJ_REBOUND_SOURCES PREPEND ${OBJ_REBOUND_DIR}/)
    add_library(obj_rebound STATIC ${OBJ_REBOUND_SOURCES})
    set(OBJ_ASSIST_SOURCES ascii_ephem.c assist.c forces.c spk.c tools.c)
    list(TRANSFORM OBJ_ASSIST_SOURCES PREPEND ${OBJ_ASSIST_DIR}/)
    add_library(obj_assist STATIC ${OBJ_ASSIST_SOURCES})
    foreach(lib obj_rebound obj_assist)
        set_target_properties(${lib} PROPERTIES
            C_STANDARD 99 C_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
        target_compile_definitions(${lib} PRIVATE _GNU_SOURCE)
        target_compile_options(${lib} PRIVATE -w)
    endforeach()
    target_include_directories(obj_rebound SYSTEM PUBLIC ${OBJ_REBOUND_DIR})
    target_link_libraries(obj_rebound PUBLIC m)
    target_include_directories(obj_assist SYSTEM PUBLIC ${OBJ_ASSIST_DIR})
    target_link_libraries(obj_assist PUBLIC obj_rebound)
    # The one file of ours that includes their headers.
    add_library(obj_assist_shim STATIC src/orbit/assist_shim.c)
    set_target_properties(obj_assist_shim PROPERTIES
        C_STANDARD 99 C_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(obj_assist_shim PRIVATE _GNU_SOURCE)
    target_compile_options(obj_assist_shim PRIVATE -Wall -Wextra)
    target_include_directories(obj_assist_shim PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/orbit)
    target_link_libraries(obj_assist_shim PRIVATE obj_assist
        Threads::Threads)
endif()

add_library(obj_orbit STATIC
    src/orbit/designation.cpp
    src/orbit/earth_approx.cpp
    src/orbit/earth_orientation.cpp
    src/orbit/eop_file.cpp
    src/orbit/known_objects.cpp
    src/orbit/orbit_file.cpp
    src/orbit/planner.cpp
    src/orbit/precise.cpp
    src/orbit/screening.cpp
    src/orbit/site_position.cpp
    src/orbit/time_scales.cpp
    src/orbit/two_body.cpp)
target_include_directories(obj_orbit PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/orbit)
target_link_libraries(obj_orbit PUBLIC obj_core obj_frame
    PRIVATE ZLIB::ZLIB Threads::Threads)
if(OBJ_WITH_ASSIST)
    target_compile_definitions(obj_orbit PRIVATE OBJ_WITH_ASSIST)
    target_link_libraries(obj_orbit PRIVATE obj_assist_shim)
endif()

# ---- Data set library ----
# The outside data files: what is installed, fetching and checking.
add_library(obj_data STATIC
    src/data/data_sets.cpp
    src/data/mpc_api.cpp)
target_include_directories(obj_data PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/data)
target_link_libraries(obj_data PUBLIC obj_core obj_orbit obj_catalog
    PRIVATE obj_json)

# ---- Report library ----
# ADES for the Minor Planet Center: the file as XML and PSV, the schema
# through libxml2, the MPC's rules beyond the schema, and the building of a
# report from measured positions.
add_library(obj_report STATIC
    src/report/ades.cpp
    src/report/ades_check.cpp
    src/report/report.cpp
    src/report/report_builder.cpp
    src/report/submit.cpp)
target_include_directories(obj_report PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/report)
target_link_libraries(obj_report PUBLIC obj_core obj_frame obj_orbit
    obj_catalog PRIVATE obj_json PkgConfig::LIBXML2)

# ---- Plan library ----
# The night's plan in a form the capture program loads: a sequence for
# N.I.N.A. made from the site's own template, and the time windows of a
# night's targets.
add_library(obj_plan STATIC
    src/plan/night_windows.cpp
    src/plan/nina_sequence.cpp)
target_include_directories(obj_plan PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plan)
target_link_libraries(obj_plan PUBLIC obj_core obj_frame obj_orbit
    PRIVATE obj_json)

# ---- Store library ----
# The MariaDB database behind the review interface: the connection, and
# the numbered steps that make its tables. Optional; without it every
# command that needs no database works as before.
if(OBJ_WITH_DB)
    pkg_check_modules(MARIADB REQUIRED IMPORTED_TARGET libmariadb)
    add_library(obj_store STATIC
        src/store/database.cpp
        src/store/migrations.cpp
        src/store/accounts.cpp
        src/store/db_settings.cpp
        src/store/night_store.cpp
        src/store/review_store.cpp
        src/store/settings.cpp)
    target_include_directories(obj_store PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/store)
    target_link_libraries(obj_store PUBLIC obj_core obj_frame
        PRIVATE PkgConfig::MARIADB)

    # ---- API library ----
    # The review server: JSON answers about the nights on record, on the
    # loopback address.
    add_library(obj_api STATIC
        src/api/api_queries.cpp
        src/api/cutout.cpp
        src/api/data_page.cpp
        src/api/frame_pictures.cpp
        src/api/report_store.cpp
        src/api/review_server.cpp
        src/api/submission_store.cpp)
    target_include_directories(obj_api PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/api)
    target_link_libraries(obj_api PUBLIC obj_store obj_solve obj_report
        obj_data PRIVATE obj_json obj_httplib)
    # The self-signed certificate and the names the LAN reaches this
    # machine by.
    if(OBJ_WITH_TLS)
        target_sources(obj_api PRIVATE src/api/tls.cpp)
        target_compile_definitions(obj_api PUBLIC OBJ_WITH_TLS)
        target_link_libraries(obj_api PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
endif()

# ---- Command-line program ----
add_executable(objectica src/cli/objectica.cpp)
target_link_libraries(objectica PRIVATE obj_core obj_frame obj_calib
    obj_extract obj_catalog obj_solve obj_phot obj_orbit obj_data
    obj_report obj_plan)
# Where the program looks for its data files: the installed copy first, then
# the source tree, so a build run in place works without installing.
target_compile_definitions(objectica PRIVATE
    OBJ_INSTALL_DATA_DIR="${CMAKE_INSTALL_PREFIX}/share/objectica"
    OBJ_SOURCE_CONFIG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/config")

if(OBJ_WITH_DB)
    target_link_libraries(objectica PRIVATE obj_store obj_api)
    target_compile_definitions(objectica PRIVATE OBJ_WITH_DB)
endif()

install(TARGETS objectica RUNTIME DESTINATION bin)
install(DIRECTORY web/ DESTINATION share/objectica/web)
install(FILES config/dialects.json config/ades_values.json
    config/observatory.example.json
    DESTINATION share/objectica)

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

    foreach(name utc_time angle bayer fits_file dialect observatory
        xisf_file wbpp_log calibrate parallel sequence master selection
        bad_pixels detection background find small_solve profile fit
        psf_field measure reference_catalog catalog_rows catalog_cache
        gaia_catalog projection match solve wcs_cards zero_point
        error_model frame_quality sky_sources grappa_catalog sha256
        known_trail)
        add_executable(${name}_test tests/${name}_test.cpp)
        target_include_directories(${name}_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(${name}_test PRIVATE
            obj_phot obj_solve obj_catalog obj_extract obj_calib obj_frame
            PkgConfig::CFITSIO)
        add_test(NAME ${name}_test COMMAND ${name}_test)
    endforeach()
    foreach(name time_scales earth_orientation site_position designation
        orbit_file two_body screening eop_file precise assist
        known_objects planner)
        add_executable(${name}_test tests/${name}_test.cpp)
        target_include_directories(${name}_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(${name}_test PRIVATE obj_orbit ZLIB::ZLIB)
        add_test(NAME ${name}_test COMMAND ${name}_test)
    endforeach()
    # The report library. The tests of the MPC's schema run only when
    # OBJ_TEST_ADES_XSD names submit.xsd, which is not in the repository.
    foreach(name ades ades_check report submit)
        add_executable(${name}_test tests/${name}_test.cpp)
        target_include_directories(${name}_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(${name}_test PRIVATE obj_report)
        add_test(NAME ${name}_test COMMAND ${name}_test
            ${CMAKE_CURRENT_SOURCE_DIR}/config/ades_values.json
            ${CMAKE_CURRENT_BINARY_DIR})
    endforeach()
    # The plan library: N.I.N.A. sequences from an invented template; the
    # site's own only when OBJ_TEST_NINA_TEMPLATE names it.
    add_executable(nina_sequence_test tests/nina_sequence_test.cpp)
    target_include_directories(nina_sequence_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(nina_sequence_test PRIVATE obj_plan obj_json)
    add_test(NAME nina_sequence_test COMMAND nina_sequence_test)
    add_executable(night_windows_test tests/night_windows_test.cpp)
    target_include_directories(night_windows_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(night_windows_test PRIVATE obj_plan)
    add_test(NAME night_windows_test COMMAND night_windows_test)
    # The PNG writer, read back by a reader written apart from it.
    add_executable(png_file_test tests/png_file_test.cpp)
    target_include_directories(png_file_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(png_file_test PRIVATE obj_frame ZLIB::ZLIB)
    add_test(NAME png_file_test COMMAND png_file_test
        ${CMAKE_CURRENT_BINARY_DIR})
    # HMAC-SHA-256 and PBKDF2 against the RFCs' test vectors.
    add_executable(pbkdf2_test tests/pbkdf2_test.cpp)
    target_include_directories(pbkdf2_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(pbkdf2_test PRIVATE obj_core)
    add_test(NAME pbkdf2_test COMMAND pbkdf2_test)
    add_executable(run_program_test tests/run_program_test.cpp)
    target_include_directories(run_program_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(run_program_test PRIVATE obj_core)
    add_test(NAME run_program_test COMMAND run_program_test
        ${CMAKE_CURRENT_BINARY_DIR})
    # The database layer. Its server tests run only when OBJ_TEST_DB names
    # a database whose name ends in _test, which they empty.
    if(OBJ_WITH_DB)
        add_executable(store_test tests/store_test.cpp)
        target_include_directories(store_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(store_test PRIVATE obj_store)
        add_test(NAME store_test COMMAND store_test
            ${CMAKE_CURRENT_BINARY_DIR})
        add_executable(night_store_test tests/night_store_test.cpp)
        target_include_directories(night_store_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(night_store_test PRIVATE obj_store)
        add_test(NAME night_store_test COMMAND night_store_test
            ${CMAKE_CURRENT_BINARY_DIR})
        add_executable(cutout_test tests/cutout_test.cpp)
        target_include_directories(cutout_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(cutout_test PRIVATE obj_api)
        add_test(NAME cutout_test COMMAND cutout_test)
        add_executable(api_test tests/api_test.cpp)
        target_include_directories(api_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(api_test PRIVATE obj_api obj_json obj_httplib
            PkgConfig::CFITSIO Threads::Threads)
        add_test(NAME api_test COMMAND api_test
            ${CMAKE_CURRENT_BINARY_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/config/dialects.json
            ${CMAKE_CURRENT_SOURCE_DIR}/web
            ${CMAKE_CURRENT_SOURCE_DIR}/config/ades_values.json)
        # The pages' script must at least parse. Node is not needed to
        # build or run Objectica; without it this check is left out.
        find_program(OBJ_NODE node)
        if(OBJ_NODE)
            add_test(NAME pages_script_parses
                COMMAND ${OBJ_NODE} --check
                    ${CMAKE_CURRENT_SOURCE_DIR}/web/app.js)
        endif()
        add_executable(accounts_test tests/accounts_test.cpp)
        target_include_directories(accounts_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(accounts_test PRIVATE obj_store)
        add_test(NAME accounts_test COMMAND accounts_test)
        # These empty the same database, so they must not run together.
        set_tests_properties(store_test night_store_test api_test
            accounts_test PROPERTIES RESOURCE_LOCK test_database)
    endif()
    add_executable(report_builder_test tests/report_builder_test.cpp)
    target_include_directories(report_builder_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(report_builder_test PRIVATE obj_report)
    add_test(NAME report_builder_test COMMAND report_builder_test
        ${CMAKE_CURRENT_SOURCE_DIR}/config/ades_values.json)
    # The downloader against a web server inside the test, on loopback.
    add_executable(download_test tests/download_test.cpp)
    target_include_directories(download_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(download_test PRIVATE obj_catalog obj_httplib
        Threads::Threads)
    add_test(NAME download_test COMMAND download_test
        ${CMAKE_CURRENT_BINARY_DIR})
    add_executable(mpc_api_test tests/mpc_api_test.cpp)
    target_include_directories(mpc_api_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(mpc_api_test PRIVATE obj_data ZLIB::ZLIB)
    add_test(NAME mpc_api_test COMMAND mpc_api_test
        ${CMAKE_CURRENT_BINARY_DIR})
    add_executable(data_sets_test tests/data_sets_test.cpp)
    target_include_directories(data_sets_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(data_sets_test PRIVATE obj_data ZLIB::ZLIB)
    add_test(NAME data_sets_test COMMAND data_sets_test
        ${CMAKE_CURRENT_BINARY_DIR})
    # The shipped dialect table must load, and the frame command must work on
    # a file made for the purpose.
    set_tests_properties(dialect_test PROPERTIES ENVIRONMENT
        "OBJ_TEST_DIALECTS=${CMAKE_CURRENT_SOURCE_DIR}/config/dialects.json")
    set_tests_properties(observatory_test PROPERTIES ENVIRONMENT
        "OBJ_TEST_OBSERVATORY=${CMAKE_CURRENT_SOURCE_DIR}/config/observatory.example.json")

    # The program itself, run as a user would run it.
    add_test(NAME cli_version COMMAND objectica --version)
    set_tests_properties(cli_version PROPERTIES
        PASS_REGULAR_EXPRESSION "^objectica ${PROJECT_VERSION}\n$")
    add_test(NAME cli_help COMMAND objectica --help)
    set_tests_properties(cli_help PROPERTIES
        PASS_REGULAR_EXPRESSION "Usage: ")
    add_test(NAME cli_threads COMMAND objectica --threads 3 info)
    set_tests_properties(cli_threads PROPERTIES
        PASS_REGULAR_EXPRESSION "threads in use    3\n")
    add_test(NAME cli_threads_env COMMAND objectica info)
    set_tests_properties(cli_threads_env PROPERTIES
        ENVIRONMENT "OBJECTICA_THREADS=7"
        PASS_REGULAR_EXPRESSION "threads in use    7\n")
    add_test(NAME cli_threads_outranks_env COMMAND objectica --threads 2 info)
    set_tests_properties(cli_threads_outranks_env PROPERTIES
        ENVIRONMENT "OBJECTICA_THREADS=7"
        PASS_REGULAR_EXPRESSION "threads in use    2\n")
    add_test(NAME cli_threads_zero COMMAND objectica --threads 0 info)
    set_tests_properties(cli_threads_zero PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_threads_bad_env COMMAND objectica info)
    set_tests_properties(cli_threads_bad_env PROPERTIES
        ENVIRONMENT "OBJECTICA_THREADS=lots" WILL_FAIL TRUE)
    add_test(NAME cli_threads_no_command COMMAND objectica --threads 4)
    set_tests_properties(cli_threads_no_command PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_info COMMAND objectica info)
    set_tests_properties(cli_info PROPERTIES
        PASS_REGULAR_EXPRESSION "version +${PROJECT_VERSION}")
    add_test(NAME cli_no_command COMMAND objectica)
    set_tests_properties(cli_no_command PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_unknown_command COMMAND objectica no-such-command)
    set_tests_properties(cli_unknown_command PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_frame_missing_file
        COMMAND objectica frame /no/such/file.fits)
    set_tests_properties(cli_frame_missing_file PROPERTIES WILL_FAIL TRUE)
    # The whole path a user takes, on files made for the purpose: build
    # masters, register them, find the sequence held, choose, calibrate.
    add_executable(make_test_frames tests/make_test_frames.cpp)
    target_include_directories(make_test_frames PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(make_test_frames PRIVATE
        obj_solve obj_catalog obj_extract obj_frame PkgConfig::CFITSIO)
    add_executable(plant_known tests/plant_known.cpp)
    target_include_directories(plant_known PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(plant_known PRIVATE obj_solve obj_frame)
    add_test(NAME cli_selection_workflow
        COMMAND ${CMAKE_COMMAND}
            -DOBJECTICA=$<TARGET_FILE:objectica>
            -DMAKE_FRAMES=$<TARGET_FILE:make_test_frames>
            -DPLANT_KNOWN=$<TARGET_FILE:plant_known>
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/workflow_test
            -DDIALECTS=${CMAKE_CURRENT_SOURCE_DIR}/config/dialects.json
            -DWITH_ASSIST=${OBJ_WITH_ASSIST}
            -DWITH_DB=${OBJ_WITH_DB}
            -DWITH_TLS=${OBJ_WITH_TLS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/selection_workflow.cmake)
    # It records a night in the test database, which the store's tests
    # empty, so it must not run beside them.
    set_tests_properties(cli_selection_workflow PROPERTIES
        RESOURCE_LOCK test_database)
    if(OBJ_WITH_DB)
        # After the store's tests, which leave the test database empty, so
        # that the workflow meets tables not yet made.
        set_tests_properties(cli_selection_workflow PROPERTIES
            DEPENDS "store_test;night_store_test;api_test;accounts_test")
    endif()
    # Every function has a comment directly before it. Needs only a
    # Python 3 interpreter; without one the check is left out.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME function_comments
            COMMAND ${Python3_EXECUTABLE} -I
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_function_comments.py
                ${CMAKE_CURRENT_SOURCE_DIR})
    endif()
    add_test(NAME cli_master_no_files
        COMMAND objectica master -o /dev/null /no/such/folder)
    set_tests_properties(cli_master_no_files PROPERTIES WILL_FAIL TRUE)
    add_test(NAME cli_calibrate_masters_and_wbpp
        COMMAND objectica calibrate --from-wbpp --dark d.fits
            -o /dev/null /no/such/light.fits)
    set_tests_properties(cli_calibrate_masters_and_wbpp PROPERTIES
        PASS_REGULAR_EXPRESSION "not both")
endif()
