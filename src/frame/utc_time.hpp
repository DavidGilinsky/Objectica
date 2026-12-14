// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/utc_time.hpp
// Purpose:       A UTC instant with nanosecond resolution, parsed from and
//                written to the ISO 8601 form FITS headers and ADES use.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace objectica {

// Nanoseconds since 1970-01-01T00:00:00 UTC, counted as if every day had
// 86400 seconds. Leap seconds are therefore not represented: an interval that
// spans one comes out 1 s short. None has been inserted since 2016, and no
// exposure spans one, so the simplification is deliberate.
struct Utc_time {
    std::int64_t ns = 0;
};

// True when both are the same instant, to the nanosecond.
inline bool
operator==(Utc_time a, Utc_time b)
{
    return a.ns == b.ns;
}

// Accepts YYYY-MM-DDThh:mm:ss with an optional fraction of 1 to 9 digits and
// an optional trailing Z. ASI cameras write 7 fraction digits. Returns nothing
// for any other form, including a date with no time.
std::optional<Utc_time> parse_utc(const std::string &text);

// YYYY-MM-DDThh:mm:ss[.fff...], rounded to `digits` fraction digits (0 to 9),
// with no trailing Z; callers that need one append it.
std::string format_utc(Utc_time t, int digits);

// The instant `seconds` after `t` (before it if negative), rounded to a whole
// nanosecond.
Utc_time add_seconds(Utc_time t, double seconds);

// b minus a, in seconds.
double seconds_between(Utc_time a, Utc_time b);

}  // namespace objectica
