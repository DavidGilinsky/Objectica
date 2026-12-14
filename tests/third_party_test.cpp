// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/third_party_test.cpp
// Purpose:       Confirms the vendored headers compile under this project's
//                flags and are the versions third_party/README.md records.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <string>

#include "httplib.h"
#include "json.hpp"
#include "test_util.hpp"

// Checks the versions of the vendored cpp-httplib and JSON headers and
// parses 1 JSON text.
int
main()
{
    test::check_eq(std::string(CPPHTTPLIB_VERSION), std::string("0.15.3"),
        "cpp-httplib version matches third_party/README.md");
    test::check_eq(NLOHMANN_JSON_VERSION_MAJOR, 3, "json major version");
    test::check_eq(NLOHMANN_JSON_VERSION_MINOR, 11, "json minor version");
    test::check_eq(NLOHMANN_JSON_VERSION_PATCH, 3, "json patch version");

    // One round trip, so a header that compiles but is broken still fails.
    const nlohmann::json parsed = nlohmann::json::parse("{\"stn\":\"XXX\"}");
    test::check_eq(parsed.at("stn").get<std::string>(), std::string("XXX"),
        "json parse round trip");

    return test::test_result();
}
