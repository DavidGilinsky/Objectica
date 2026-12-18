// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/plan/night_windows.cpp
// Purpose:       A night's targets given time windows, and an instant on a
//                time zone's clock.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "night_windows.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>

namespace objectica {

namespace {

constexpr std::int64_t k_ns_per_s = 1000000000LL;
constexpr std::int64_t k_ns_per_min = 60LL * k_ns_per_s;

// The first whole minute at or after `t`.
Utc_time
next_whole_minute(Utc_time t)
{
    std::int64_t m = t.ns / k_ns_per_min;
    if (m * k_ns_per_min < t.ns) {
        ++m;
    }
    Utc_time out;
    out.ns = m * k_ns_per_min;
    return out;
}

// True when the request is observable throughout the window from `start`
// for `minutes`, checked at the start, the end and every `step` between.
bool
observable_throughout(const Window_request &r, Utc_time start,
    double minutes, double step)
{
    for (double m = 0.0; m < minutes; m += step) {
        if (!r.observable(add_seconds(start, 60.0 * m))) {
            return false;
        }
    }
    return r.observable(add_seconds(start, 60.0 * minutes));
}

// The system's time zone folder.
std::filesystem::path
zone_folder()
{
    const char *dir = std::getenv("TZDIR");
    return dir != nullptr && *dir != '\0' ? std::filesystem::path(dir) :
        std::filesystem::path("/usr/share/zoneinfo");
}

// Serializes changes to TZ, which the C library reads globally.
std::mutex &
zone_lock()
{
    static std::mutex m;
    return m;
}

}  // namespace

// Places the requests in the dark hours.
Window_plan
plan_windows(const std::vector<Window_request> &requests,
    Utc_time dark_start, Utc_time dark_end, double step_minutes)
{
    if (!(seconds_between(dark_start, dark_end) > 0.0)) {
        throw std::invalid_argument("the dark hours end before they begin");
    }
    if (!(step_minutes > 0.0)) {
        throw std::invalid_argument("the step must be above 0");
    }
    for (const Window_request &r : requests) {
        if (!(r.minutes > 0.0) || !r.observable) {
            throw std::invalid_argument("request '" + r.name + "' needs a "
                "window above 0 and a way to say when it is observable");
        }
    }
    std::vector<std::size_t> order(requests.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a,
        std::size_t b) {
        if (requests[a].first != requests[b].first) {
            return requests[a].first;
        }
        if (requests[a].hours != requests[b].hours) {
            return requests[a].hours < requests[b].hours;
        }
        return requests[a].name < requests[b].name;
    });
    const Utc_time first_start = next_whole_minute(dark_start);
    Window_plan plan;
    for (const std::size_t i : order) {
        const Window_request &r = requests[i];
        // The starts that leave the window inside the dark hours, nearest
        // the best time first.
        std::vector<Utc_time> starts;
        for (double m = 0.0;; m += step_minutes) {
            const Utc_time s = add_seconds(first_start, 60.0 * m);
            if (seconds_between(add_seconds(s, 60.0 * r.minutes),
                dark_end) < 0.0) {
                break;
            }
            starts.push_back(s);
        }
        const Utc_time aim = add_seconds(r.best, -30.0 * r.minutes);
        std::stable_sort(starts.begin(), starts.end(), [&](Utc_time a,
            Utc_time b) {
            return std::fabs(seconds_between(aim, a)) <
                std::fabs(seconds_between(aim, b));
        });
        bool ever = false;
        std::optional<Utc_time> chosen;
        for (const Utc_time s : starts) {
            if (!observable_throughout(r, s, r.minutes, step_minutes)) {
                continue;
            }
            ever = true;
            const Utc_time e = add_seconds(s, 60.0 * r.minutes);
            bool free = true;
            for (const Planned_window &w : plan.windows) {
                if (seconds_between(s, w.end) > 0.0 &&
                    seconds_between(w.start, e) > 0.0) {
                    free = false;
                    break;
                }
            }
            if (free) {
                chosen = s;
                break;
            }
        }
        if (chosen) {
            Planned_window w;
            w.request = i;
            w.start = *chosen;
            w.end = add_seconds(*chosen, 60.0 * r.minutes);
            plan.windows.push_back(w);
        } else {
            plan.left_out.emplace_back(i, ever ? "no free window: the "
                "night is taken where it is observable" : "not observable "
                "for a whole window of " + std::to_string(static_cast<int>(
                std::lround(r.minutes))) + " minutes in the dark hours");
        }
    }
    std::sort(plan.windows.begin(), plan.windows.end(), [](
        const Planned_window &a, const Planned_window &b) {
        return a.start.ns < b.start.ns;
    });
    return plan;
}

// An instant on a time zone's clock.
Local_time
local_time(Utc_time t, const std::string &zone)
{
    const bool plain_utc = zone == "UTC";
    if (!plain_utc && (zone.empty() || zone.front() == '/' ||
        zone.find("..") != std::string::npos ||
        !std::filesystem::is_regular_file(zone_folder() / zone))) {
        throw std::invalid_argument("'" + zone + "' is not a time zone of "
            "this system's time zone data");
    }
    std::int64_t s = t.ns / k_ns_per_s;
    if (s * k_ns_per_s > t.ns) {
        --s;
    }
    const std::time_t when = static_cast<std::time_t>(s);
    std::tm parts{};
    {
        std::lock_guard<std::mutex> hold(zone_lock());
        const char *was = std::getenv("TZ");
        const std::optional<std::string> saved = was != nullptr ?
            std::optional<std::string>(was) : std::nullopt;
        setenv("TZ", plain_utc ? "UTC0" : zone.c_str(), 1);
        tzset();
        localtime_r(&when, &parts);
        if (saved) {
            setenv("TZ", saved->c_str(), 1);
        } else {
            unsetenv("TZ");
        }
        tzset();
    }
    Local_time out;
    out.year = parts.tm_year + 1900;
    out.month = parts.tm_mon + 1;
    out.day = parts.tm_mday;
    out.clock.hours = parts.tm_hour;
    out.clock.minutes = parts.tm_min;
    out.clock.seconds = std::min(parts.tm_sec, 59);
    out.zone_abbreviation = parts.tm_zone != nullptr ? parts.tm_zone : "";
    out.utc_offset_s = parts.tm_gmtoff;
    return out;
}

}  // namespace objectica
