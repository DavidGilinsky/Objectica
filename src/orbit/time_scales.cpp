// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          time_scales.cpp
// Purpose:       Leap second table and the conversions between UTC, TAI,
//                TT, TDB and UT1. Formula sources are named in
//                time_scales.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "time_scales.hpp"

#include <cmath>
#include <sstream>
#include <stdexcept>

namespace objectica {

namespace {

constexpr std::int64_t k_ns_per_second = 1000000000;
constexpr std::int64_t k_ns_per_day = 86400 * k_ns_per_second;

// Julian date of 1972-01-01 0h UTC, the first row with whole seconds.
constexpr double k_jd_first_row = 2441317.5;

struct Built_in_row {
    double jd;              // 0h UTC of the day the value begins
    int tai_minus_utc;      // seconds
};

// U.S. Naval Observatory tai-utc.dat, rows from 1972 on: the "=JD" and
// "TAI-UTC=" columns.
constexpr Built_in_row k_built_in[] = {
    {2441317.5, 10}, {2441499.5, 11}, {2441683.5, 12}, {2442048.5, 13},
    {2442413.5, 14}, {2442778.5, 15}, {2443144.5, 16}, {2443509.5, 17},
    {2443874.5, 18}, {2444239.5, 19}, {2444786.5, 20}, {2445151.5, 21},
    {2445516.5, 22}, {2446247.5, 23}, {2447161.5, 24}, {2447892.5, 25},
    {2448257.5, 26}, {2448804.5, 27}, {2449169.5, 28}, {2449534.5, 29},
    {2450083.5, 30}, {2450630.5, 31}, {2451179.5, 32}, {2453736.5, 33},
    {2454832.5, 34}, {2456109.5, 35}, {2457204.5, 36}, {2457754.5, 37},
};

// 2027-07-01 0h UTC: the first instant after the last date at which a
// leap second can still be announced, per Bulletin C 72.
constexpr double k_built_in_confirmed_until_jd = 2461587.5;

// A Julian date that is a midnight, as nanoseconds of Utc_time.
std::int64_t
midnight_ns(double jd)
{
    const double days = jd - k_jd_unix_epoch;
    return static_cast<std::int64_t>(std::llround(days)) * k_ns_per_day;
}

// floor(a / b) and the matching remainder, for b > 0.
void
floor_divide(std::int64_t a, std::int64_t b, std::int64_t &quotient,
    std::int64_t &remainder)
{
    quotient = a / b;
    remainder = a % b;
    if (remainder < 0) {
        remainder += b;
        quotient -= 1;
    }
}

}  // namespace

// The date with `seconds` added to its fraction.
Julian_date
add_seconds(Julian_date date, double seconds)
{
    date.fraction += seconds / k_seconds_per_day;
    return date;
}

// Julian centuries of 36525 days from J2000.0 to the date.
double
centuries_since_j2000(Julian_date date)
{
    return ((date.day - k_jd_j2000) + date.fraction) / k_days_per_century;
}

// The table made from the rows compiled in above.
Leap_table
Leap_table::built_in()
{
    Leap_table table;
    for (const Built_in_row &row : k_built_in) {
        Entry entry;
        entry.from_ns = midnight_ns(row.jd);
        entry.tai_minus_utc = row.tai_minus_utc;
        table.entries_.push_back(entry);
    }
    table.confirmed_until_ns_ = midnight_ns(k_built_in_confirmed_until_jd);
    return table;
}

// Reads the rows from 1972 on that hold "=JD" and "TAI-UTC=". Throws
// std::runtime_error for a row that cannot be read, is not a whole second at a
// midnight, or is out of order, and when no row is found.
Leap_table
Leap_table::from_tai_utc_dat(const std::string &text,
    Utc_time confirmed_until)
{
    // A row reads
    //  2017 JAN  1 =JD 2457754.5  TAI-UTC=  37.0       S + (MJD - ...
    Leap_table table;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        const std::size_t jd_at = line.find("=JD");
        const std::size_t value_at = line.find("TAI-UTC=");
        if (jd_at == std::string::npos || value_at == std::string::npos) {
            continue;
        }
        double jd = 0.0;
        double value = 0.0;
        try {
            jd = std::stod(line.substr(jd_at + 3));
            value = std::stod(line.substr(value_at + 8));
        } catch (const std::exception &) {
            throw std::runtime_error("leap second table: unreadable row: " +
                line);
        }
        if (jd < k_jd_first_row) {
            continue;
        }
        if (jd - std::floor(jd) != 0.5 || value != std::round(value)) {
            throw std::runtime_error("leap second table: a row from 1972 "
                "on is not a whole second at a midnight: " + line);
        }
        Entry entry;
        entry.from_ns = midnight_ns(jd);
        entry.tai_minus_utc = static_cast<int>(value);
        if (!table.entries_.empty() &&
            (entry.from_ns <= table.entries_.back().from_ns ||
            entry.tai_minus_utc <= table.entries_.back().tai_minus_utc)) {
            throw std::runtime_error("leap second table: rows are not in "
                "increasing order: " + line);
        }
        table.entries_.push_back(entry);
    }
    if (table.entries_.empty()) {
        throw std::runtime_error("leap second table: no row from 1972 on");
    }
    table.confirmed_until_ns_ = confirmed_until.ns;
    return table;
}

// TAI - UTC at an instant: the value of the last entry begun by then. No value
// before the first entry; not confirmed from confirmed_until on.
std::optional<Tai_utc>
Leap_table::lookup(Utc_time utc) const
{
    if (entries_.empty() || utc.ns < entries_.front().from_ns) {
        return std::nullopt;
    }
    Tai_utc found;
    for (const Entry &entry : entries_) {
        if (utc.ns < entry.from_ns) {
            break;
        }
        found.seconds = entry.tai_minus_utc;
    }
    found.confirmed = utc.ns < confirmed_until_ns_;
    return found;
}

// The number of entries.
std::size_t
Leap_table::size() const
{
    return entries_.size();
}

// The first instant the table does not vouch for.
Utc_time
Leap_table::confirmed_until() const
{
    Utc_time t;
    t.ns = confirmed_until_ns_;
    return t;
}

// The instant the last entry began; the zero of Utc_time for an empty table.
Utc_time
Leap_table::last_change() const
{
    Utc_time t;
    t.ns = entries_.empty() ? 0 : entries_.back().from_ns;
    return t;
}

// TAI - UTC of the last entry, in seconds; 0 for an empty table.
int
Leap_table::last_value() const
{
    return entries_.empty() ? 0 : entries_.back().tai_minus_utc;
}

// The time stamp split into whole days from 1970-01-01 and the fraction of the
// day.
Julian_date
utc_julian_date(Utc_time utc)
{
    std::int64_t days = 0;
    std::int64_t ns_of_day = 0;
    floor_divide(utc.ns, k_ns_per_day, days, ns_of_day);
    Julian_date date;
    date.day = k_jd_unix_epoch + static_cast<double>(days);
    date.fraction = static_cast<double>(ns_of_day) /
        static_cast<double>(k_ns_per_day);
    return date;
}

// The UTC date with TAI - UTC and k_tt_minus_tai added.
Julian_date
tt_from_utc(Utc_time utc, int tai_minus_utc)
{
    return add_seconds(utc_julian_date(utc),
        static_cast<double>(tai_minus_utc) + k_tt_minus_tai);
}

// The UTC date with UT1 - UTC, in seconds, added.
Julian_date
ut1_from_utc(Utc_time utc, double ut1_minus_utc)
{
    return add_seconds(utc_julian_date(utc), ut1_minus_utc);
}

// TDB - TT in seconds at a TT date: the sum of 7 sine terms.
double
tdb_minus_tt(Julian_date tt)
{
    // Circular 179, equation 2.6. Amplitudes in seconds, arguments in
    // radians, t in Julian centuries of TT from J2000.0.
    const double t = centuries_since_j2000(tt);
    return 0.001657 * std::sin(628.3076 * t + 6.2401) +
        0.000022 * std::sin(575.3385 * t + 4.2970) +
        0.000014 * std::sin(1256.6152 * t + 6.1969) +
        0.000005 * std::sin(606.9777 * t + 4.0212) +
        0.000005 * std::sin(52.9691 * t + 0.4444) +
        0.000002 * std::sin(21.3299 * t + 5.5431) +
        0.000010 * t * std::sin(628.3076 * t + 4.2490);
}

// The TT date with TDB - TT added.
Julian_date
tdb_from_tt(Julian_date tt)
{
    return add_seconds(tt, tdb_minus_tt(tt));
}

}  // namespace objectica
