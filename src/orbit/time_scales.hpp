// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          time_scales.hpp
// Purpose:       The time scales an ephemeris needs, from a UTC time stamp:
//                TAI by the leap second table, TT by its defined offset,
//                TDB by a short series, UT1 by a supplied difference.
//                Instants are carried as 2-part Julian dates so that no
//                precision is lost. Sources, units, validity and accuracy
//                are stated at each declaration.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "utc_time.hpp"

namespace objectica {

// ---- Constants (exact by definition unless marked) ----

constexpr double k_seconds_per_day = 86400.0;
// Julian date of J2000.0, 2000 January 1 12h.
constexpr double k_jd_j2000 = 2451545.0;
constexpr double k_days_per_century = 36525.0;
// Julian date of 1970-01-01 0h, the zero of Utc_time.
constexpr double k_jd_unix_epoch = 2440587.5;
// TT - TAI in seconds. USNO Circular 179, section 2.2 ("TAI+32.184 s").
constexpr double k_tt_minus_tai = 32.184;

// ---- Julian date in 2 parts ----

// The Julian date is `day + fraction`. A double holds a whole Julian date
// only to about 40 microseconds; kept apart, the fraction is good to
// about 10 picoseconds. `day` ends in .5 (a midnight) when made here, and
// `fraction` then lies in [0, 1) but for the seconds added by a change of
// time scale, which may carry it a little outside.
struct Julian_date {
    double day = 0.0;
    double fraction = 0.0;
};

// The instant `seconds` later, in the same time scale.
Julian_date add_seconds(Julian_date date, double seconds);

// Julian centuries of 36525 days from J2000.0 in the date's own time
// scale: the argument T of the precession and nutation polynomials.
double centuries_since_j2000(Julian_date date);

// ---- Leap seconds ----

struct Tai_utc {
    int seconds = 0;        // TAI - UTC
    // False when the time is later than the table is known to cover, so a
    // leap second may have been announced since. The value is then the
    // last one in the table.
    bool confirmed = false;
};

// TAI - UTC since 1972-01-01, when UTC began to differ from TAI by whole
// seconds. Earlier UTC ran at a different rate and is not supported.
class Leap_table {
public:
    // The table compiled in: 28 entries from 1972-01-01 (10 s) to
    // 2017-01-01 (37 s), transcribed from the U.S. Naval Observatory file
    // tai-utc.dat, and confirmed through 2027-06-30 by IERS Bulletin C 72
    // of 2026-07-06 ("NO leap second will be introduced at the end of
    // December 2026").
    static Leap_table built_in();

    // From the text of a tai-utc.dat file. Rows before 1972 are skipped.
    // `confirmed_until` is the first instant the file does not vouch for,
    // which the file itself does not state. Throws std::runtime_error
    // when no usable row is found or the rows are out of order.
    static Leap_table from_tai_utc_dat(const std::string &text,
        Utc_time confirmed_until);

    // No value before 1972-01-01.
    std::optional<Tai_utc> lookup(Utc_time utc) const;

    // The number of entries in the table.
    std::size_t size() const;

    // The first instant the table does not vouch for.
    Utc_time confirmed_until() const;

    // The last entry: the instant it began and its TAI - UTC.
    Utc_time last_change() const;
    // TAI - UTC of the last entry, in seconds; 0 for an empty table.
    int last_value() const;

private:
    struct Entry {
        std::int64_t from_ns = 0;   // Utc_time from which the value holds
        int tai_minus_utc = 0;
    };
    std::vector<Entry> entries_;
    std::int64_t confirmed_until_ns_ = 0;
};

// ---- Conversions ----

// The UTC time stamp as a 2-part Julian date. A UTC day with a leap
// second has 86401 seconds; Utc_time cannot name the leap second itself
// (23:59:60), and every other instant converts correctly.
Julian_date utc_julian_date(Utc_time utc);

// TT = UTC + (TAI - UTC) + 32.184 s. Exact to the rounding of a double,
// about 10 picoseconds.
Julian_date tt_from_utc(Utc_time utc, int tai_minus_utc);

// UT1 = UTC + (UT1 - UTC), the difference in seconds from IERS Bulletin A
// (it never exceeds 0.9 s in size).
Julian_date ut1_from_utc(Utc_time utc, double ut1_minus_utc);

// TDB - TT in seconds, at the geocenter. USNO Circular 179, equation 2.6:
// 7 terms of the series of Fairhead and Bretagnon (1990). Stated accuracy
// "about 10 microseconds from 1600 to 2200"; the value never exceeds
// 0.0017 s in size. Against ERFA's 787-term eraDtdb the largest
// difference found over 1990 to 2060 is in tests/time_scales_test.cpp.
double tdb_minus_tt(Julian_date tt);

// The same instant in TDB: the TT date with tdb_minus_tt added.
Julian_date tdb_from_tt(Julian_date tt);

}  // namespace objectica
