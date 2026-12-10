// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/parallel.hpp
// Purpose:       Running a loop over rows on every core (requirement R-603).
//                The smallest thing that works; a pool with a memory budget
//                replaces it when whole frames run side by side.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace objectica {

// Calls fn(begin, end) on disjoint ranges that together cover [0, count),
// one range per thread. `threads` of 0 means as many as the machine has.
// fn must be safe to run concurrently on different ranges. If any call
// throws, the first exception is rethrown here after all threads finish.
template <typename Fn>
void
parallel_ranges(long count, unsigned threads, Fn fn)
{
    if (count <= 0) {
        return;
    }
    if (threads == 0) {
        threads = std::max(1u, std::thread::hardware_concurrency());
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
