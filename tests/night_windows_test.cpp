// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/night_windows_test.cpp
// Purpose:       Tests of a night's time windows (placing, preferring,
//                avoiding and leaving out) and of an instant on a time
//                zone's clock.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

#include "night_windows.hpp"
#include "test_util.hpp"

namespace {

using objectica::Utc_time;
using objectica::Window_request;

// An instant from its text.
Utc_time
at(const char *text)
{
    return *objectica::parse_utc(text);
}

// A request observable at all times.
Window_request
always(const std::string &name, const char *best, double hours,
    double minutes = 30.0)
{
    Window_request r;
    r.name = name;
    r.best = at(best);
    r.hours = hours;
    r.minutes = minutes;
    r.observable = [](Utc_time) {
        return true;
    };
    return r;
}

// Minutes from `a` to `b`.
double
minutes(Utc_time a, Utc_time b)
{
    return objectica::seconds_between(a, b) / 60.0;
}

// 2 objects best at the same time: the one with fewer hours goes there,
// the other beside it, and the windows neither overlap nor leave the dark.
void
test_placing()
{
    const Utc_time dark_start = at("2026-12-20T01:17:42");
    const Utc_time dark_end = at("2026-12-20T12:40:00");
    const std::vector<Window_request> r = {
        always("long", "2026-12-20T06:00:00", 8.0),
        always("short", "2026-12-20T06:00:00", 2.0),
    };
    const auto plan = objectica::plan_windows(r, dark_start, dark_end);
    test::check_eq(plan.windows.size(), std::size_t(2), "both placed");
    test::check(plan.left_out.empty(), "none left out");
    if (plan.windows.size() != 2) {
        return;
    }
    const auto &a = plan.windows[0];
    const auto &b = plan.windows[1];
    test::check(minutes(a.end, b.start) >= 0.0, "in time order, apart");
    // The starts are 01:18 and every 5 minutes, so "short" gets 05:43, 2
    // minutes from centered on 06:00, and "long" the nearest free start,
    // 06:13 (28 minutes from its aim) before 05:13 (32).
    const auto &short_one = r[a.request].name == "short" ? a : b;
    const auto &long_one = r[a.request].name == "short" ? b : a;
    test::check(std::abs(minutes(at("2026-12-20T05:45:00"),
        short_one.start)) < 3.0, "the shorter-lived object centered on its "
        "best time");
    test::check_eq(objectica::format_utc(long_one.start, 0),
        std::string("2026-12-20T06:13:00"), "the other beside it, on the "
        "nearer side");
    for (const auto &w : plan.windows) {
        test::check(minutes(dark_start, w.start) >= 0.0 &&
            minutes(w.end, dark_end) >= 0.0, "inside the dark hours");
        test::check_eq(w.start.ns % 60000000000LL, std::int64_t(0),
            "starts on a whole minute");
        test::check(std::abs(minutes(w.start, w.end) - 30.0) < 1e-9,
            "30 minutes long");
    }
}

// An object marked first takes the only room, ahead of one with fewer
// hours; a stretch where an object is not observable is avoided.
void
test_preferring_and_avoiding()
{
    const Utc_time dark_start = at("2026-12-20T02:00:00");
    const Utc_time dark_end = at("2026-12-20T02:40:00");
    std::vector<Window_request> r = {
        always("brief", "2026-12-20T02:20:00", 0.5),
        always("second night", "2026-12-20T02:20:00", 6.0),
    };
    r[1].first = true;
    const auto plan = objectica::plan_windows(r, dark_start, dark_end);
    test::check(plan.windows.size() == 1 && r[plan.windows[0].request].name
        == "second night", "the object needing a second night is placed");
    test::check(plan.left_out.size() == 1 &&
        plan.left_out[0].second.find("no free window") != std::string::npos,
        "the other is left out for want of room");
    Window_request gap = always("gap", "2026-12-20T05:00:00", 4.0);
    gap.observable = [](Utc_time t) {
        return t.ns < at("2026-12-20T04:50:00").ns ||
            t.ns > at("2026-12-20T05:20:00").ns;
    };
    const auto avoided = objectica::plan_windows({gap},
        at("2026-12-20T02:00:00"), at("2026-12-20T09:00:00"));
    test::check(avoided.windows.size() == 1, "placed around the gap");
    if (!avoided.windows.empty()) {
        const auto &w = avoided.windows[0];
        test::check(w.end.ns < at("2026-12-20T04:50:00").ns ||
            w.start.ns > at("2026-12-20T05:20:00").ns, "the gap avoided");
    }
    Window_request never = always("never", "2026-12-20T05:00:00", 0.0);
    never.observable = [](Utc_time) {
        return false;
    };
    const auto none = objectica::plan_windows({never},
        at("2026-12-20T02:00:00"), at("2026-12-20T09:00:00"));
    test::check(none.windows.empty() && none.left_out.size() == 1 &&
        none.left_out[0].second.find("not observable") != std::string::npos,
        "an object never observable is left out, saying so");
    const auto too_long = objectica::plan_windows({always("x",
        "2026-12-20T02:10:00", 1.0, 90.0)}, at("2026-12-20T02:00:00"),
        at("2026-12-20T03:00:00"));
    test::check(too_long.windows.empty(), "a window longer than the night "
        "is left out");
}

// Bad arguments are refused.
void
test_refusals()
{
    const auto refused = [](const std::vector<Window_request> &r,
        const char *from, const char *to, double step) {
        try {
            objectica::plan_windows(r, at(from), at(to), step);
        } catch (const std::invalid_argument &) {
            return true;
        }
        return false;
    };
    test::check(refused({}, "2026-12-20T05:00:00", "2026-12-20T04:00:00",
        5.0), "dark hours backward");
    test::check(refused({}, "2026-12-20T04:00:00", "2026-12-20T05:00:00",
        0.0), "a step of 0");
    Window_request zero = always("zero", "2026-12-20T04:30:00", 1.0, 0.0);
    test::check(refused({zero}, "2026-12-20T04:00:00",
        "2026-12-20T05:00:00", 5.0), "a window of 0 minutes");
    Window_request blind = always("blind", "2026-12-20T04:30:00", 1.0);
    blind.observable = nullptr;
    test::check(refused({blind}, "2026-12-20T04:00:00",
        "2026-12-20T05:00:00", 5.0), "no way to say when it is up");
}

// Instants on a zone's clock, and zones refused.
void
test_local_time()
{
    const auto u = objectica::local_time(at("2026-12-20T03:04:05.9"), "UTC");
    test::check(u.year == 2026 && u.month == 12 && u.day == 20 &&
        u.clock.hours == 3 && u.clock.minutes == 4 && u.clock.seconds == 5 &&
        u.utc_offset_s == 0, "UTC, to the second below");
    setenv("TZ", "Asia/Tokyo", 1);
    const auto w = objectica::local_time(at("2026-01-15T23:30:00"),
        "Europe/Berlin");
    test::check(w.day == 16 && w.clock.hours == 0 && w.clock.minutes == 30 &&
        w.utc_offset_s == 3600, "Berlin in winter, the date rolled over");
    const auto s = objectica::local_time(at("2026-07-15T12:00:00"),
        "Europe/Berlin");
    test::check(s.clock.hours == 14 && s.utc_offset_s == 7200,
        "Berlin in summer");
    const auto f = objectica::local_time(at("2026-07-15T12:00:00"),
        "Etc/GMT+7");
    test::check(f.clock.hours == 5 && f.utc_offset_s == -25200,
        "a fixed zone 7 hours behind");
    const char *tz = std::getenv("TZ");
    test::check(tz != nullptr && std::string(tz) == "Asia/Tokyo",
        "TZ put back");
    for (const char *bad : {"Nowhere/Atlantis", "", "/etc/passwd",
        "../zoneinfo/UTC"}) {
        bool threw = false;
        try {
            objectica::local_time(at("2026-07-15T12:00:00"), bad);
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        test::check(threw, std::string("zone refused: '") + bad + "'");
    }
}

}  // namespace

// Runs the tests.
int
main()
{
    test_placing();
    test_preferring_and_avoiding();
    test_refusals();
    test_local_time();
    return test::test_result();
}
