// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          time_scales_test.cpp
// Purpose:       Tests of the time scales: the leap second table against
//                ERFA and at its edges, a table read from text, TT and
//                TDB against ERFA, TDB against JPL Horizons, and the
//                2-part Julian date.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <stdexcept>
#include <string>

#include "erfa_reference.hpp"
#include "test_util.hpp"
#include "time_scales.hpp"

using namespace objectica;

namespace {

// Limits, each beside the largest difference from ERFA found at 7586
// instants from 1990 to 2060.
constexpr double k_tt_limit_s = 1.0e-9;            // found 1.9e-11
constexpr double k_tdb_limit_s = 15.0e-6;          // found 9.3e-6

// The UTC instant the text names. Text that does not parse is recorded as a
// failed check and gives a default Utc_time.
Utc_time
utc(const std::string &text)
{
    const std::optional<Utc_time> t = parse_utc(text);
    test::check(t.has_value(), "parse " + text);
    return t ? *t : Utc_time();
}

// The built-in leap second table must have 28 rows, give ERFA's TAI - UTC at
// every reference instant, nothing before 1972, step at the midnight of
// 2017-01-01 to the nanosecond, and vouch for its value through June 2027
// only.
void
test_built_in_table()
{
    const Leap_table table = Leap_table::built_in();
    test::check_eq(table.size(), std::size_t(28), "28 rows from 1972");

    for (const erfa_reference::Case &c : erfa_reference::k_cases) {
        Utc_time t;
        t.ns = c.utc_ns;
        const std::optional<Tai_utc> found = table.lookup(t);
        test::check(found.has_value(), "a value at " + format_utc(t, 1));
        if (found) {
            test::check_eq(found->seconds, c.tai_minus_utc,
                "TAI-UTC as ERFA has it at " + format_utc(t, 1));
        }
    }

    // The edges: nothing before 1972, and a step exactly at a midnight.
    test::check(!table.lookup(utc("1971-12-31T23:59:59")).has_value(),
        "no value before 1972");
    test::check_eq(table.lookup(utc("1972-01-01T00:00:00"))->seconds, 10,
        "10 s from 1972-01-01");
    Utc_time step = utc("2017-01-01T00:00:00");
    test::check_eq(table.lookup(step)->seconds, 37, "37 s at the step");
    step.ns -= 1;
    test::check_eq(table.lookup(step)->seconds, 36,
        "36 s a nanosecond before it");

    // Bulletin C 72 vouches through 2027-06-30.
    test::check(table.lookup(utc("2027-06-30T23:59:59"))->confirmed,
        "confirmed through June 2027");
    const Tai_utc later = *table.lookup(utc("2027-07-01T00:00:00"));
    test::check(!later.confirmed, "not confirmed from July 2027");
    test::check_eq(later.seconds, 37, "the last value is still given");
}

// A table read from text in the USNO file's layout must skip the row before
// 1972, take up a new row, and be confirmed until the date given. Text with
// no rows, rows out of order and a fraction of a second are refused.
void
test_table_from_text()
{
    // Rows in the layout of the U.S. Naval Observatory file; the last is
    // invented, to show a new row is taken up.
    const std::string text =
        " 1968 FEB  1 =JD 2439887.5  TAI-UTC=   4.2131700 S + (MJD - 39126.)"
        " X 0.002592 S\n"
        " 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.0       S + (MJD - 41317.)"
        " X 0.0      S\n"
        " 1972 JUL  1 =JD 2441499.5  TAI-UTC=  11.0       S + (MJD - 41317.)"
        " X 0.0      S\n"
        " 2031 JAN  1 =JD 2462867.5  TAI-UTC=  12.0       S + (MJD - 41317.)"
        " X 0.0      S\n";
    const Leap_table table = Leap_table::from_tai_utc_dat(text,
        utc("2031-07-01T00:00:00"));
    test::check_eq(table.size(), std::size_t(3), "the 1968 row is skipped");
    test::check_eq(table.lookup(utc("1972-03-01T00:00:00"))->seconds, 10,
        "first row");
    test::check_eq(table.lookup(utc("2000-01-01T00:00:00"))->seconds, 11,
        "second row");
    test::check_eq(table.lookup(utc("2031-01-01T00:00:00"))->seconds, 12,
        "the new row");
    test::check(table.lookup(utc("2031-06-01T00:00:00"))->confirmed,
        "confirmed until the date given");
    test::check(!table.lookup(utc("2031-07-01T00:00:00"))->confirmed,
        "and not after");

    bool threw = false;
    try {
        Leap_table::from_tai_utc_dat("nothing here\n", Utc_time());
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "text with no rows is refused");

    threw = false;
    try {
        Leap_table::from_tai_utc_dat(
            " 1972 JUL  1 =JD 2441499.5  TAI-UTC=  11.0 S\n"
            " 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.0 S\n", Utc_time());
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "rows out of order are refused");

    threw = false;
    try {
        Leap_table::from_tai_utc_dat(
            " 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.5 S\n", Utc_time());
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a fraction of a second is refused");
}

// The 2-part Julian date of a UTC instant must have a midnight as its day
// part, also before 1970; add_seconds and centuries_since_j2000 must give
// the worked values.
void
test_julian_date()
{
    const Julian_date j2000 = utc_julian_date(utc("2000-01-01T12:00:00"));
    test::check_eq(j2000.day, 2451544.5, "day part is a midnight");
    test::check_eq(j2000.fraction, 0.5, "noon is half a day");
    test::check_eq(centuries_since_j2000(j2000), 0.0, "0 at J2000.0");

    // Before 1970 the day still rounds down.
    const Julian_date early = utc_julian_date(utc("1969-12-31T18:00:00"));
    test::check_eq(early.day, 2440586.5, "day before the zero of Utc_time");
    test::check_eq(early.fraction, 0.75, "18 h");

    const Julian_date later = add_seconds(j2000, 43200.0);
    test::check_eq(later.day + later.fraction, 2451545.5, "half a day on");

    Julian_date century;
    century.day = k_jd_j2000 + k_days_per_century;
    test::check_eq(centuries_since_j2000(century), 1.0, "1 century");
}

// At every reference instant TT, TDB - TT and UT1 must match ERFA within the
// limits above, and 2 UTC stamps 1 s apart across the leap second at the end
// of 2016 must be 2 s apart in TT.
void
test_tt_and_tdb()
{
    for (const erfa_reference::Case &c : erfa_reference::k_cases) {
        Utc_time t;
        t.ns = c.utc_ns;
        const std::string when = format_utc(t, 1);
        const Julian_date tt = tt_from_utc(t, c.tai_minus_utc);
        const double diff_s = ((tt.day - c.tt_day) +
            (tt.fraction - c.tt_fraction)) * k_seconds_per_day;
        test::check(std::fabs(diff_s) < k_tt_limit_s, "TT at " + when);
        test::check(std::fabs(tdb_minus_tt(tt) - c.tdb_minus_tt) <
            k_tdb_limit_s, "TDB-TT at " + when);

        const Julian_date ut1 = ut1_from_utc(t, c.ut1_minus_utc);
        const Julian_date plain = utc_julian_date(t);
        const double ut1_s = ((ut1.day - plain.day) +
            (ut1.fraction - plain.fraction)) * k_seconds_per_day;
        test::check(std::fabs(ut1_s - c.ut1_minus_utc) < 1.0e-9,
            "UT1 at " + when);
    }

    // TT runs on through a leap second: the 2 UTC stamps 1 s apart
    // across the end of 2016 are 2 s apart in TT.
    const Leap_table table = Leap_table::built_in();
    const Utc_time before = utc("2016-12-31T23:59:59");
    const Utc_time after = utc("2017-01-01T00:00:00");
    const Julian_date a = tt_from_utc(before, table.lookup(before)->seconds);
    const Julian_date b = tt_from_utc(after, table.lookup(after)->seconds);
    const double span_s = ((b.day - a.day) + (b.fraction - a.fraction)) *
        k_seconds_per_day;
    test::check(std::fabs(span_s - 2.0) < 1.0e-9,
        "2 s of TT across the leap second");
}

// JPL Horizons, a source independent of ERFA: its vector tables list
// TDB - UT at each epoch, and with UTC - TAI = -37 s that is TDB - TT +
// 69.184 s. The 4 epochs are Julian dates in TDB (which serves as TT
// here: 2 ms moves the series by under 1e-9 s).
void
test_tdb_against_horizons()
{
    struct Row {
        double jd_tdb;
        double tdb_minus_ut;    // seconds, as Horizons printed it
    };
    const Row rows[] = {
        {2461200.5, 69.184704},
        {2461386.5, 69.183364},
        {2461390.5, 69.183472},
        {2461394.5, 69.183581},
    };
    for (const Row &row : rows) {
        Julian_date tt;
        tt.day = row.jd_tdb;
        const double horizons = row.tdb_minus_ut - 37.0 - k_tt_minus_tai;
        test::check(std::fabs(tdb_minus_tt(tt) - horizons) < k_tdb_limit_s,
            "TDB-TT as Horizons has it at JD " + std::to_string(row.jd_tdb));
    }
}

}  // namespace

// Runs the time scale tests: the leap second tables, the Julian date, TT and
// TDB against ERFA, and TDB against Horizons.
int
main()
{
    test_built_in_table();
    test_table_from_text();
    test_julian_date();
    test_tt_and_tdb();
    test_tdb_against_horizons();
    return test::test_result();
}
