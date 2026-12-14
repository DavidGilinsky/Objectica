// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/parallel_test.cpp
// Purpose:       Tests for parallel_ranges: full coverage with no overlap for
//                awkward counts and thread numbers, and exception passing.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "parallel.hpp"
#include "test_util.hpp"

// Runs the tests of parallel_ranges (coverage, exceptions, the thread limit
// and its environment variable), parse_thread_count and parallel_chunks.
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
    // ---- parallel_chunks: work handed out in small pieces ----
    using objectica::parallel_chunks;
    using objectica::set_thread_limit;
    set_thread_limit(8);
    {
        // Every item once, in pieces no larger than the grain, and more
        // pieces than threads.
        const long count = 1003;
        std::vector<std::atomic<int>> seen(count);
        std::atomic<long> calls(0);
        std::atomic<long> largest(0);
        parallel_chunks(count, 0, 10, [&](long begin, long end) {
            ++calls;
            long was = largest.load();
            while (end - begin > was &&
                !largest.compare_exchange_weak(was, end - begin)) {
            }
            for (long i = begin; i < end; ++i) {
                ++seen[static_cast<std::size_t>(i)];
            }
        });
        bool once = true;
        for (const auto &n : seen) {
            once = once && n.load() == 1;
        }
        test::check(once, "chunks: every item exactly once");
        test::check_eq(calls.load(), 101L, "chunks: 1003 items by 10 are "
            "101 pieces");
        test::check_eq(largest.load(), 10L, "chunks: no piece above the "
            "grain");
    }
    {
        // No more threads at once than the limit, and the work of 1 slow
        // piece does not hold the rest: with 4 threads and 40 pieces of
        // which the first sleeps, the other 39 are done by other threads
        // while it sleeps.
        set_thread_limit(4);
        std::atomic<int> active(0);
        std::atomic<int> most(0);
        std::atomic<int> done_while_first_slept(0);
        std::atomic<bool> first_sleeping(false);
        parallel_chunks(40, 0, 1, [&](long begin, long) {
            const int now = ++active;
            int was = most.load();
            while (now > was && !most.compare_exchange_weak(was, now)) {
            }
            if (begin == 0) {
                first_sleeping = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                first_sleeping = false;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                if (first_sleeping) {
                    ++done_while_first_slept;
                }
            }
            --active;
        });
        test::check(most.load() <= 4, "chunks: no more threads at once "
            "than the limit");
        // A count asked for above the limit is held to it too.
        most = 0;
        parallel_chunks(40, 16, 1, [&](long, long) {
            const int now = ++active;
            int was = most.load();
            while (now > was && !most.compare_exchange_weak(was, now)) {
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            --active;
        });
        test::check(most.load() <= 4 && most.load() >= 2,
            "chunks: 16 threads asked under a limit of 4 run as 4 at "
            "most");
        test::check(done_while_first_slept.load() >= 30,
            "chunks: a slow piece does not hold the others (" +
            std::to_string(done_while_first_slept.load()) + " of 39 done "
            "meanwhile)");
    }
    {
        // A grain of 0 chooses count / (16 x threads), at least 1.
        set_thread_limit(4);
        std::atomic<long> calls(0);
        parallel_chunks(6400, 0, 0, [&](long begin, long end) {
            ++calls;
            test::check(end - begin == 100, "chunks: the chosen grain is "
                "100 for 6400 items on 4 threads");
        });
        test::check_eq(calls.load(), 64L, "chunks: 64 pieces of 100");
        calls = 0;
        parallel_chunks(5, 0, 0, [&](long begin, long end) {
            calls += end - begin;
        });
        test::check_eq(calls.load(), 5L, "chunks: fewer items than "
            "threads are all done");
        calls = 0;
        parallel_chunks(0, 0, 0, [&](long, long) { ++calls; });
        test::check_eq(calls.load(), 0L, "chunks: nothing to do, no call");
    }
    {
        // 1 thread: the pieces in order, on the calling thread.
        set_thread_limit(1);
        std::vector<long> begins;
        const std::thread::id here = std::this_thread::get_id();
        bool same_thread = true;
        parallel_chunks(25, 0, 10, [&](long begin, long) {
            begins.push_back(begin);
            same_thread = same_thread &&
                std::this_thread::get_id() == here;
        });
        test::check(begins == std::vector<long>({0, 10, 20}) && same_thread,
            "chunks: with 1 thread, in order on the caller's thread");
    }
    {
        // An exception is passed on, and pieces not yet started are not.
        set_thread_limit(4);
        std::atomic<long> started(0);
        bool threw = false;
        try {
            parallel_chunks(100000, 0, 1, [&](long begin, long) {
                ++started;
                if (begin == 3) {
                    throw std::runtime_error("piece 3");
                }
                std::this_thread::sleep_for(std::chrono::microseconds(50));
            });
        } catch (const std::runtime_error &e) {
            threw = std::string(e.what()) == "piece 3";
        }
        test::check(threw, "chunks: the exception is rethrown");
        test::check(started.load() < 50000, "chunks: after an exception "
            "the rest is not started (" + std::to_string(started.load()) +
            " of 100000 were)");
    }
    set_thread_limit(0);
    return test::test_result();
}
