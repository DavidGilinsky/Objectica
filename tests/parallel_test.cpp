// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/parallel_test.cpp
// Purpose:       Tests for parallel_ranges: full coverage with no overlap for
//                awkward counts and thread numbers, and exception passing.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "parallel.hpp"
#include "test_util.hpp"

int
main()
{
    for (long count : {0L, 1L, 2L, 7L, 64L, 1001L}) {
        for (unsigned threads : {0u, 1u, 2u, 3u, 16u, 200u}) {
            std::vector<std::atomic<int>> hits(
                static_cast<std::size_t>(count));
            for (auto &h : hits) {
                h = 0;
            }
            objectica::parallel_ranges(count, threads,
                [&](long begin, long end) {
                    for (long i = begin; i < end; ++i) {
                        ++hits[static_cast<std::size_t>(i)];
                    }
                });
            bool once = true;
            for (auto &h : hits) {
                once = once && h == 1;
            }
            test::check(once, "every index visited exactly once: count " +
                std::to_string(count) + ", threads " +
                std::to_string(threads));
        }
    }

    bool caught = false;
    try {
        objectica::parallel_ranges(100, 4, [](long begin, long) {
            if (begin == 0) {
                throw std::runtime_error("boom");
            }
        });
    } catch (const std::runtime_error &e) {
        caught = std::string(e.what()) == "boom";
    }
    test::check(caught, "an exception in a worker reaches the caller");

    // The limit bounds how many ranges a call makes, whether the count
    // was left to the default or asked for.
    const auto ranges = [](unsigned threads) {
        std::atomic<int> calls(0);
        objectica::parallel_ranges(1000, threads, [&](long, long) {
            ++calls;
        });
        return calls.load();
    };
    objectica::set_thread_limit(3);
    test::check_eq(objectica::thread_limit(), 3u, "the limit as set");
    test::check_eq(ranges(0), 3, "the default takes the limit");
    test::check_eq(ranges(16), 3, "a count asked for is held to it");
    test::check_eq(ranges(2), 2, "a count under it is kept");
    objectica::set_thread_limit(1);
    test::check_eq(ranges(0), 1, "a limit of 1 runs in the caller");
    // With no limit set the environment variable is the limit, and one
    // that is not a count is passed over.
    objectica::set_thread_limit(0);
    setenv(objectica::k_threads_variable, "5", 1);
    test::check_eq(objectica::thread_limit(), 5u, "from the environment");
    test::check_eq(ranges(0), 5, "the default takes it");
    objectica::set_thread_limit(2);
    test::check_eq(ranges(0), 2, "a limit set outranks the environment");
    objectica::set_thread_limit(0);
    setenv(objectica::k_threads_variable, "many", 1);
    const unsigned all = objectica::thread_limit();
    test::check(all >= 1 && all == std::max(1u,
        std::thread::hardware_concurrency()),
        "a variable that is not a count is passed over");
    unsetenv(objectica::k_threads_variable);

    unsigned parsed = 0;
    test::check(objectica::parse_thread_count("12", parsed) && parsed == 12,
        "12 is a count");
    for (const char *bad : {"", "0", "-3", "4x", " 4", "1.5", "1234567"}) {
        test::check(!objectica::parse_thread_count(bad, parsed),
            std::string("not a count: '") + bad + "'");
    }
    return test::test_result();
}
