// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/build_info_test.cpp
// Purpose:       Tests for build_info(): the version matches the generated
//                header, the compiler is named, and the formatted text has
//                one line per field, including the unknown-thread-count case.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <algorithm>
#include <string>

#include "build_info.hpp"
#include "objectica/version.hpp"
#include "test_util.hpp"

namespace {

// True when text holds part.
bool
contains(const std::string &text, const std::string &part)
{
    return text.find(part) != std::string::npos;
}

}  // namespace

// Holds build_info to the generated version and a named compiler, and
// format_build_info to 1 line per field, with 0 hardware threads printed as
// unknown and an empty build type as not recorded. Takes no arguments.
int
main()
{
    const objectica::Build_info info = objectica::build_info();

    test::check_eq(info.version, std::string(OBJECTICA_VERSION),
        "version comes from the generated header");
    test::check(!info.compiler.empty(), "compiler is named");
    test::check(info.compiler != "unknown",
        "compiler is one we recognize");
    test::check(!info.gpu_backend, "no GPU back end exists yet");

    const std::string text = objectica::format_build_info(info);
    test::check_eq(std::count(text.begin(), text.end(), '\n'), 5,
        "one line per field");
    test::check(contains(text, "version           " + info.version + "\n"),
        "version line");
    test::check(contains(text, "gpu back end      not built\n"),
        "gpu line says not built");

    // The OS may decline to report a thread count; that must read as
    // unknown, not as zero threads.
    objectica::Build_info odd = info;
    odd.hardware_threads = 0;
    odd.build_type.clear();
    odd.gpu_backend = true;
    const std::string odd_text = objectica::format_build_info(odd);
    test::check(contains(odd_text, "hardware threads  unknown\n"),
        "zero threads prints as unknown");
    test::check(contains(odd_text, "build type        not recorded\n"),
        "empty build type prints as not recorded");
    test::check(contains(odd_text, "gpu back end      built\n"),
        "gpu line follows the flag");

    return test::test_result();
}
