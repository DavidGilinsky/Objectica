// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/utc_time.cpp
// Purpose:       Parsing, formatting and arithmetic for Utc_time. Calendar
//                conversion uses the proleptic Gregorian calendar.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "utc_time.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>

namespace objectica {

namespace {

constexpr std::int64_t k_ns_per_s = 1000000000;
constexpr std::int64_t k_s_per_day = 86400;

// Days from 1970-01-01 to the given civil date (Howard Hinnant's algorithm).
std::int64_t
days_from_civil(std::int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

// The civil date `z` days after 1970-01-01 (before it if negative), as year,
// month (1 to 12) and day; the inverse of days_from_civil.
void
civil_from_days(std::int64_t z, std::int64_t &y, unsigned &m, unsigned &d)
{
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe =
        (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = static_cast<std::int64_t>(yoe) + era * 400 + (m <= 2);
}

// Days in month `m` (1 to 12) of year `y` by the Gregorian leap year rule.
unsigned
days_in_month(std::int64_t y, unsigned m)
{
    static const unsigned k_days[] = {31, 28, 31, 30, 31, 30,
                                      31, 31, 30, 31, 30, 31};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (m == 2 && leap) {
        return 29;
    }
    return k_days[m - 1];
}

// Reads exactly `count` digits at `pos`, advancing it. False if any is not
// a digit or the text is too short.
bool
read_digits(const std::string &s, std::size_t &pos, int count, int &out)
{
    if (pos + static_cast<std::size_t>(count) > s.size()) {
        return false;
    }
    int value = 0;
    for (int i = 0; i < count; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[pos + i]);
        if (!std::isdigit(c)) {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    pos += static_cast<std::size_t>(count);
    out = value;
    return true;
}

// Steps over the character `c` at `pos`. False, with `pos` unmoved, if the
// text does not have it there.
bool
expect(const std::string &s, std::size_t &pos, char c)
{
    if (pos >= s.size() || s[pos] != c) {
        return false;
    }
    ++pos;
    return true;
}

}  // namespace

// Parses YYYY-MM-DDThh:mm:ss with an optional fraction and Z. Nothing for any
// other form, a date the calendar does not have, or a seconds field of 60.
std::optional<Utc_time>
parse_utc(const std::string &text)
{
    std::size_t pos = 0;
    int year, month, day, hour, minute, second;
    if (!read_digits(text, pos, 4, year) || !expect(text, pos, '-') ||
        !read_digits(text, pos, 2, month) || !expect(text, pos, '-') ||
        !read_digits(text, pos, 2, day) || !expect(text, pos, 'T') ||
        !read_digits(text, pos, 2, hour) || !expect(text, pos, ':') ||
        !read_digits(text, pos, 2, minute) || !expect(text, pos, ':') ||
        !read_digits(text, pos, 2, second)) {
        return std::nullopt;
    }
    if (month < 1 || month > 12 || day < 1 ||
        day > static_cast<int>(days_in_month(year, month)) || hour > 23 ||
        minute > 59 || second > 59) {
        return std::nullopt;
    }
    std::int64_t frac_ns = 0;
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        int digits = 0;
        std::int64_t scale = k_ns_per_s;
        while (pos < text.size() &&
            std::isdigit(static_cast<unsigned char>(text[pos]))) {
            if (digits == 9) {
                return std::nullopt;
            }
            scale /= 10;
            frac_ns += (text[pos] - '0') * scale;
            ++digits;
            ++pos;
        }
        if (digits == 0) {
            return std::nullopt;
        }
    }
    if (pos < text.size() && text[pos] == 'Z') {
        ++pos;
    }
    if (pos != text.size()) {
        return std::nullopt;
    }
    const std::int64_t days = days_from_civil(year, month, day);
    const std::int64_t secs =
        days * k_s_per_day + hour * 3600 + minute * 60 + second;
    Utc_time t;
    t.ns = secs * k_ns_per_s + frac_ns;
    return t;
}

// Writes the instant as YYYY-MM-DDThh:mm:ss with `digits` fraction digits
// (held to 0 to 9), rounded to the nearest, a half going away from zero.
std::string
format_utc(Utc_time t, int digits)
{
    if (digits < 0) {
        digits = 0;
    }
    if (digits > 9) {
        digits = 9;
    }
    // Round to the requested precision first, so a carry reaches the date.
    std::int64_t unit = 1;
    for (int i = digits; i < 9; ++i) {
        unit *= 10;
    }
    std::int64_t ns = t.ns;
    const std::int64_t half = unit / 2;
    ns = (ns >= 0 ? (ns + half) / unit : -((-ns + half) / unit)) * unit;

    std::int64_t secs = ns / k_ns_per_s;
    std::int64_t frac = ns % k_ns_per_s;
    if (frac < 0) {
        frac += k_ns_per_s;
        --secs;
    }
    std::int64_t days = secs / k_s_per_day;
    std::int64_t sod = secs % k_s_per_day;
    if (sod < 0) {
        sod += k_s_per_day;
        --days;
    }
    std::int64_t y;
    unsigned m, d;
    civil_from_days(days, y, m, d);

    char buf[64];
    int n = std::snprintf(buf, sizeof buf, "%04lld-%02u-%02uT%02d:%02d:%02d",
        static_cast<long long>(y), m, d, static_cast<int>(sod / 3600),
        static_cast<int>(sod % 3600 / 60), static_cast<int>(sod % 60));
    std::string out(buf, static_cast<std::size_t>(n));
    if (digits > 0) {
        n = std::snprintf(buf, sizeof buf, ".%0*lld", digits,
            static_cast<long long>(frac / unit));
        out.append(buf, static_cast<std::size_t>(n));
    }
    return out;
}

// The instant `seconds` after `t` (before it if negative), rounded to a whole
// nanosecond.
Utc_time
add_seconds(Utc_time t, double seconds)
{
    Utc_time out;
    out.ns = t.ns + static_cast<std::int64_t>(std::llround(seconds * 1e9));
    return out;
}

// b minus a, in seconds.
double
seconds_between(Utc_time a, Utc_time b)
{
    return static_cast<double>(b.ns - a.ns) / 1e9;
}

}  // namespace objectica
