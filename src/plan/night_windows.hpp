// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/plan/night_windows.hpp
// Purpose:       A night's targets given time windows that do not overlap,
//                each where its object stays observable throughout, and
//                an instant as the clock of a named time zone shows it.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The rule (docs/design-nina-sequences.md, section 5.2, proposed there and
// built as proposed): objects marked first (those needing a second night
// of a code application) are placed before the rest; within each group the
// object observable for the fewest hours goes first, since it has the
// fewest places to go. Each takes the free stretch nearest its best time
// where it is observable at the window's start, end and every step
// between. Starts fall on whole minutes, `step` apart from the first whole
// minute of the dark hours. An object that fits nowhere is left out, with
// the reason.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "nina_sequence.hpp"
#include "utc_time.hpp"

namespace objectica {

// 1 object wanting a window.
struct Window_request {
    std::string name;
    Utc_time best;              // when it is best seen; a window is put as
                                // near this as it can go
    double hours = 0.0;         // how long it is observable in the dark
    double minutes = 30.0;      // the window it needs
    bool first = false;         // placed before the others
    // Whether it can be observed at an instant (high enough, clear of the
    // Moon). Called many times; it should be quick.
    std::function<bool(Utc_time)> observable;
};

// A window given to a request.
struct Planned_window {
    std::size_t request = 0;    // into the requests
    Utc_time start;
    Utc_time end;
};

// The night's windows, in time order, and the requests left out with why.
struct Window_plan {
    std::vector<Planned_window> windows;
    std::vector<std::pair<std::size_t, std::string>> left_out;
};

// Places the requests in the dark hours from `dark_start` to `dark_end`.
// `step_minutes` is the spacing of the starts tried and of the checks
// within a window. Throws std::invalid_argument for dark hours that end
// before they begin, a step not above 0, or a window not above 0.
Window_plan plan_windows(const std::vector<Window_request> &requests,
    Utc_time dark_start, Utc_time dark_end, double step_minutes = 5.0);

// An instant as a time zone's clock shows it.
struct Local_time {
    int year = 0;
    int month = 0;
    int day = 0;
    Clock_time clock;
    std::string zone_abbreviation;  // as "MST"
    long utc_offset_s = 0;          // local minus UTC
};

// `t`, to the whole second below, on the clock of `zone`, an IANA name as
// "Europe/Berlin" or "UTC", read from the system's time zone data. Throws
// std::invalid_argument for a zone the system does not have (the C
// library would quietly take UTC for it).
Local_time local_time(Utc_time t, const std::string &zone);

}  // namespace objectica
