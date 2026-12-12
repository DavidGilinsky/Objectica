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
// Last Modified: 2026-12-12
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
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

}  // namespace objectica
