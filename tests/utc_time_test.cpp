// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/utc_time_test.cpp
// Purpose:       Tests for Utc_time: the header forms seen in real frames,
//                rejection of malformed text, rounding with carry, and
//                arithmetic.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <string>

#include "test_util.hpp"
#include "utc_time.hpp"

namespace {

using objectica::Utc_time;

// Checks that the text parses as a UTC time and prints back as `want` with
// `digits` digits of fraction.
void
round_trip(const std::string &text, int digits, const std::string &want)
{
    const auto t = objectica::parse_utc(text);
    test::check(t.has_value(), "parses: " + text);
    if (t) {
        test::check_eq(objectica::format_utc(*t, digits), want,
            "format of " + text);
    }
}

// Checks that the text does not parse as a UTC time.
void
rejects(const std::string &text)
{
    test::check(!objectica::parse_utc(text).has_value(),
        "rejects: '" + text + "'");
}

}  // namespace

// Runs the Utc_time tests: known instants, the header forms, rounding with
// carry, malformed text, and arithmetic.
int
main()
{
    // Known instants.
    const auto epoch = objectica::parse_utc("1970-01-01T00:00:00");
    test::check(epoch && epoch->ns == 0, "epoch is zero");
    const auto y2k = objectica::parse_utc("2000-01-01T12:00:00");
    test::check(y2k && y2k->ns == 946728000LL * 1000000000LL,
        "2000-01-01T12:00:00 is 946728000 s");

    // The forms the capture programs write: 3, 6 and 7 fraction digits.
    round_trip("2025-11-09T08:05:37.149", 3, "2025-11-09T08:05:37.149");
    round_trip("2026-10-04T03:36:21.852188", 6,
        "2026-10-04T03:36:21.852188");
    round_trip("2026-02-05T06:52:54.9828608", 7,
        "2026-02-05T06:52:54.9828608");
    round_trip("2026-02-05T06:52:54Z", 0, "2026-02-05T06:52:54");
    round_trip("2024-02-29T23:59:59.5", 1, "2024-02-29T23:59:59.5");

    // Rounding carries through seconds, minutes, hours, days and years.
    round_trip("2025-12-31T23:59:59.9996", 3, "2026-01-01T00:00:00.000");
    round_trip("2025-11-09T08:05:37.1494", 3, "2025-11-09T08:05:37.149");
    round_trip("2025-11-09T08:05:37.1495", 3, "2025-11-09T08:05:37.150");
    round_trip("2025-11-09T08:05:37.5", 0, "2025-11-09T08:05:38");

    rejects("");
    rejects("2025-11-09");
    rejects("2025-11-09 08:05:37");
    rejects("2025-13-09T08:05:37");
    rejects("2025-02-29T08:05:37");
    rejects("2025-11-09T24:00:00");
    rejects("2025-11-09T08:60:00");
    rejects("2025-11-09T08:05:37.");
    rejects("2025-11-09T08:05:37.1234567890");
    rejects("2025-11-09T08:05:37 UTC");
    rejects("11/8/2025 11:53:58.119 PM STD");

    // Arithmetic: a 300 s exposure's midpoint, and the difference back.
    const auto start = objectica::parse_utc("2025-11-27T04:15:52.836847");
    const auto avg = objectica::parse_utc("2025-11-27T04:18:23.402094");
    test::check(start && avg, "midpoint inputs parse");
    if (start && avg) {
        const Utc_time mid = objectica::add_seconds(*start, 150.0);
        test::check_eq(objectica::format_utc(mid, 6),
            std::string("2025-11-27T04:18:22.836847"), "start plus 150 s");
        const double diff = objectica::seconds_between(mid, *avg);
        test::check(diff > 0.5652 && diff < 0.5653,
            "difference is 0.565247 s");
        const Utc_time back = objectica::add_seconds(mid, -150.0);
        test::check(back == *start, "adding then subtracting returns");
    }
    return test::test_result();
}
