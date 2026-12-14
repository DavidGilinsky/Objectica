// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/parallel.cpp
// Purpose:       The limit on how many threads one process starts; see
//                parallel.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "parallel.hpp"

#include <atomic>
#include <cstdlib>

namespace objectica {

namespace {

// 0 until set_thread_limit names a limit.
std::atomic<unsigned> g_limit(0);

}  // namespace

// Reads 1 to 6 digits as a count above 0. False, with `count` untouched,
// for anything else.
bool
parse_thread_count(const std::string &text, unsigned &count)
{
    if (text.empty() || text.size() > 6) {
        return false;
    }
    unsigned value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + static_cast<unsigned>(c - '0');
    }
    if (value == 0) {
        return false;
    }
    count = value;
    return true;
}

// Records the limit for the process; 0 means none is set.
void
set_thread_limit(unsigned threads)
{
    g_limit = threads;
}

// The limit set, else the environment variable's valid count, else the
// machine's thread count, never under 1.
unsigned
thread_limit()
{
    const unsigned set = g_limit;
    if (set > 0) {
        return set;
    }
    const char *named = std::getenv(k_threads_variable);
    unsigned from_environment = 0;
    if (named != nullptr && parse_thread_count(named, from_environment)) {
        return from_environment;
    }
    return std::max(1u, std::thread::hardware_concurrency());
}

}  // namespace objectica
