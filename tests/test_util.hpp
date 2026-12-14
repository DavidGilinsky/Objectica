// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/test_util.hpp
// Purpose:       The whole test framework: a failure counter and 2 checks.
//                A test program calls check() or check_eq() and returns
//                test_result() from main; CTest reads the exit status.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdlib>
#include <iostream>
#include <string>

namespace test {

// The count of failed checks, 1 for the whole program.
inline int &
failures()
{
    static int count = 0;
    return count;
}

// Records a failure and keeps going, so one run reports every broken check.
inline void
check(bool ok, const std::string &what)
{
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures();
    }
}

// Records a failure when got does not equal want, printing both, and keeps
// going.
template <typename A, typename B>
void
check_eq(const A &got, const B &want, const std::string &what)
{
    if (!(got == want)) {
        std::cerr << "FAIL: " << what << ": got '" << got << "', want '"
                  << want << "'\n";
        ++failures();
    }
}

// The exit status for main: EXIT_FAILURE, with the count printed, when any
// check failed, EXIT_SUCCESS otherwise.
inline int
test_result()
{
    if (failures() != 0) {
        std::cerr << failures() << " check(s) failed\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

}  // namespace test
