// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/parallel.hpp
// Purpose:       Running a loop over rows on every core (requirement R-603).
//                The smallest thing that works; a pool with a memory budget
//                replaces it when whole frames run side by side. Until
//                then a process can be held to fewer threads than the
//                machine has cores, so that several can run side by side
//                without each assuming it owns them all.
// Created:       2026-12-10
// Last Modified: 2026-12-13
// Version:       0.3.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace objectica {

// The environment variable that limits a process's threads when nothing
// else has: a whole number from 1 to 999999.
constexpr const char *k_threads_variable = "OBJECTICA_THREADS";

// A whole number from 1 to 999999, digits only; false for anything else.
bool parse_thread_count(const std::string &text, unsigned &count);

// The most threads any one parallel_ranges call starts in this process:
// what set_thread_limit named, else the environment variable when it holds
// a valid count, else as many as the machine has. A malformed variable is
// passed over here; the program checks it at start and says so.
unsigned thread_limit();

// Names the limit for the rest of the process; 0 takes it away again. It
// bounds a count asked for explicitly as well as the default.
void set_thread_limit(unsigned threads);

// Calls fn(begin, end) on disjoint ranges that together cover [0, count),
// one range per thread. `threads` of 0 means as many as thread_limit()
// allows, and no count asked for goes above that.
// fn must be safe to run concurrently on different ranges. If any call
// throws, the first exception is rethrown here after all threads finish.
template <typename Fn>
void
parallel_ranges(long count, unsigned threads, Fn fn)
{
    if (count <= 0) {
        return;
    }
    const unsigned limit = thread_limit();
    if (threads == 0 || threads > limit) {
        threads = limit;
    }
    threads = static_cast<unsigned>(
        std::min<long>(static_cast<long>(threads), count));
    if (threads == 1) {
        fn(0L, count);
        return;
    }
    std::exception_ptr error;
    std::mutex error_lock;
    std::vector<std::thread> workers;
    const long chunk = (count + threads - 1) / threads;
    for (long begin = 0; begin < count; begin += chunk) {
        const long end = std::min(count, begin + chunk);
        workers.emplace_back([&, begin, end]() {
            try {
                fn(begin, end);
            } catch (...) {
                std::lock_guard<std::mutex> hold(error_lock);
                if (!error) {
                    error = std::current_exception();
                }
            }
        });
    }
    for (std::thread &w : workers) {
        w.join();
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

// Calls fn(begin, end) on disjoint pieces that together cover [0, count),
// handing the pieces out as threads come free. Use it where items cost
// unequal work: with 1 fixed range a thread (parallel_ranges), a thread
// whose range was light sits idle while another finishes a heavy one.
// Measured on a real frame: measuring its sources kept 20 of 80 cores busy
// with fixed ranges (design-extraction-solving.md, section 10.1).
//
// `grain` is the most items in a piece; 0 chooses count / (16 x threads),
// at least 1. fn is called many times on each thread, with pieces in no
// set order, so it must not count its calls or depend on their order: a
// result goes where its item's number says. `threads` is as in
// parallel_ranges. If any call throws, no further piece is started and the
// first exception is rethrown here after all threads finish.
template <typename Fn>
void
parallel_chunks(long count, unsigned threads, long grain, Fn fn)
{
    if (count <= 0) {
        return;
    }
    const unsigned limit = thread_limit();
    if (threads == 0 || threads > limit) {
        threads = limit;
    }
    threads = static_cast<unsigned>(
        std::min<long>(static_cast<long>(threads), count));
    if (grain <= 0) {
        grain = std::max(1L, count / (16L * static_cast<long>(threads)));
    }
    if (threads == 1) {
        for (long begin = 0; begin < count; begin += grain) {
            fn(begin, std::min(count, begin + grain));
        }
        return;
    }
    std::exception_ptr error;
    std::mutex error_lock;
    std::atomic<long> next(0);
    std::atomic<bool> failed(false);
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < threads; ++t) {
        workers.emplace_back([&]() {
            while (!failed.load()) {
                const long begin = next.fetch_add(grain);
                if (begin >= count) {
                    break;
                }
                try {
                    fn(begin, std::min(count, begin + grain));
                } catch (...) {
                    failed.store(true);
                    std::lock_guard<std::mutex> hold(error_lock);
                    if (!error) {
                        error = std::current_exception();
                    }
                }
            }
        });
    }
    for (std::thread &w : workers) {
        w.join();
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

}  // namespace objectica
