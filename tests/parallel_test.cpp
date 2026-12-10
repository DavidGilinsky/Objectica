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
#include <atomic>
#include <stdexcept>
#include <string>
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
    return test::test_result();
}
