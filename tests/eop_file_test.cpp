// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          eop_file_test.cpp
// Purpose:       Tests of eop_file.cpp on an invented file in the layout of
//                the IERS finals2000A file: every column read, values
//                between days, a leap second, the file's edges, and files
//                that must be refused. The real file is read when
//                OBJ_TEST_FINALS names it.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "eop_file.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr double k_arcsec_test = 3.14159265358979323846 / (180.0 * 3600.0);

// One line in the file's columns: date in 1-6, MJD in 8-15, flag in 17,
// pole x in 19-27 and its error in 28-36, pole y in 38-46 and its error in
// 47-55, flag in 58, UT1 - UTC in 59-68 and its error in 69-78. Every
// value is invented.
std::string
finals_line(int yymmdd, double mjd, char pole_flag, double x, double y,
    char ut1_flag, double ut1)
{
    char text[128];
    std::snprintf(text, sizeof text,
        "%6d %8.2f %c %9.6f%9.6f %9.6f%9.6f  %c%10.7f%10.7f", yymmdd, mjd,
        pole_flag, x, 0.000031, y, 0.000042, ut1_flag, ut1, 0.0000123);
    return text;
}

// 4 consecutive days in the file's layout, MJD 61375 to 61378, the first with
// the real file's further columns after it. UT1 - UTC is predicted from the
// third day and the pole on the fourth.
std::string
invented_file()
{
    std::string text;
    text += finals_line(261201, 61375.0, 'I', 0.123456, 0.345678, 'I',
        -0.1234567) + "  1.1652 0.0085  I     0.369    0.053\n";
    text += finals_line(261202, 61376.0, 'I', 0.125456, 0.343678, 'I',
        -0.1254567) + "\n";
    text += finals_line(261203, 61377.0, 'I', 0.127456, 0.341678, 'P',
        -0.1264567) + "\n";
    text += finals_line(261204, 61378.0, 'P', 0.129456, 0.339678, 'P',
        -0.1284567) + "\n";
    return text;
}

// The UTC instant of a Modified Julian Date.
Utc_time
at_mjd(double mjd)
{
    Utc_time t;
    t.ns = std::llround((mjd - 40587.0) * 86400.0e9);
    return t;
}

// True when a and b differ by no more than the tolerance.
bool
near(double a, double b, double tolerance)
{
    return std::fabs(a - b) <= tolerance;
}

// The fixture is in the file's columns, and from_finals reads 4 rows with the
// first row's values, the pole's and UT1's predicted flags separately, and the
// last day with a measured UT1 - UTC.
void
test_columns()
{
    const std::string text = invented_file();
    // The fixture itself is in the layout: MJD ends at column 15, the
    // flags are at 17 and 58, UT1 - UTC ends at column 68.
    const std::string first = text.substr(0, text.find('\n'));
    test::check(first.substr(7, 8) == "61375.00" && first[16] == 'I' &&
        first[57] == 'I' && first.substr(58, 10) == "-0.1234567" &&
        first.substr(18, 9) == " 0.123456" &&
        first.substr(37, 9) == " 0.345678", "the fixture is in the layout");
    const Eop_table table = Eop_table::from_finals(text);
    test::check_eq(table.rows().size(), std::size_t(4), "4 rows");
    const Eop_row &a = table.rows()[0];
    test::check(a.mjd_utc == 61375.0 && near(a.pole_x_arcsec, 0.123456,
        1e-12) && near(a.pole_y_arcsec, 0.345678, 1e-12) &&
        near(a.ut1_minus_utc, -0.1234567, 1e-12), "the first row's values");
    test::check(!a.pole_predicted && !a.ut1_predicted, "measured");
    test::check(!table.rows()[2].pole_predicted &&
        table.rows()[2].ut1_predicted, "the 2 flags are read separately");
    test::check(table.rows()[3].pole_predicted, "predicted pole");
    test::check_eq(table.last_measured_mjd(), 61376.0,
        "the last day with a measured UT1 - UTC");
}

// A pole on the negative side fills all 9 columns of each coordinate, so
// a reader whose columns are 1 off loses the sign or a digit.
void
test_full_width()
{
    const std::string text =
        finals_line(261201, 61375.0, 'P', -0.123456, -0.345678, 'I',
        -0.1234567) + "\n";
    test::check(text.substr(18, 9) == "-0.123456" &&
        text.substr(37, 9) == "-0.345678", "both coordinates fill their "
        "columns");
    const Eop_table table = Eop_table::from_finals(text);
    test::check(table.rows().size() == 1 &&
        near(table.rows()[0].pole_x_arcsec, -0.123456, 1e-12) &&
        near(table.rows()[0].pole_y_arcsec, -0.345678, 1e-12),
        "a negative pole is read whole");
    test::check(table.rows()[0].pole_predicted &&
        !table.rows()[0].ut1_predicted, "its flags the other way round");
    const auto only = table.lookup(at_mjd(61375.0));
    test::check(only && near(only->orientation.ut1_minus_utc, -0.1234567,
        1e-12) && only->predicted, "a file of 1 day serves that day");
}

// lookup gives a day's values on the day (the pole in radians) and a straight
// line between days, marks a value that rests on a predicted day, and serves
// the first and last instants and nothing beyond. mjd_of gives an instant's
// date.
void
test_between_days()
{
    const Eop_table table = Eop_table::from_finals(invented_file());
    const auto on_day = table.lookup(at_mjd(61376.0));
    test::check(on_day && near(on_day->orientation.ut1_minus_utc,
        -0.1254567, 1e-12), "on a day, the day's value");
    test::check(on_day && near(on_day->orientation.pole.x,
        0.125456 * k_arcsec_test, 1e-18) &&
        near(on_day->orientation.pole.y, 0.343678 * k_arcsec_test, 1e-18),
        "the pole in radians");
    const auto quarter = table.lookup(at_mjd(61375.25));
    test::check(quarter && near(quarter->orientation.ut1_minus_utc,
        -0.1234567 - 0.25 * 0.002, 1e-10), "a quarter of the way");
    test::check(quarter && near(quarter->orientation.pole.x,
        (0.123456 + 0.25 * 0.002) * k_arcsec_test, 1e-16) &&
        near(quarter->orientation.pole.y,
        (0.345678 - 0.25 * 0.002) * k_arcsec_test, 1e-16),
        "the pole a quarter of the way");
    test::check(quarter && !quarter->predicted, "between measured days");
    const auto mixed = table.lookup(at_mjd(61376.5));
    test::check(mixed && mixed->predicted,
        "a value resting on a predicted day says so");
    // The edges: the first and last instants are served, nothing beyond.
    test::check(table.lookup(at_mjd(61375.0)).has_value(), "the first day");
    const auto last = table.lookup(at_mjd(61378.0));
    test::check(last && near(last->orientation.ut1_minus_utc, -0.1284567,
        1e-12), "the last day");
    test::check(!table.lookup(at_mjd(61374.999)).has_value(),
        "nothing before the file");
    test::check(!table.lookup(at_mjd(61378.001)).has_value(),
        "nothing after the file");
    test::check(near(mjd_of(at_mjd(61376.5)), 61376.5, 1e-9),
        "the date of an instant");
    // 2000-01-01T12:00:00 UTC is MJD 51544.5.
    test::check(near(mjd_of(*parse_utc("2000-01-01T12:00:00")), 51544.5,
        1e-9), "MJD 51544.5 is noon of 2000-01-01");
}

// Across a leap second, where UT1 - UTC jumps by 1 s, the value before follows
// the old count and the value at and after it the new one.
void
test_leap_second()
{
    // UT1 - UTC falls to -0.6 s and a leap second at the start of the
    // third day lifts it by 1 s.
    std::string text;
    text += finals_line(270629, 61585.0, 'I', 0.1, 0.3, 'I', -0.5980000) +
        "\n";
    text += finals_line(270630, 61586.0, 'I', 0.1, 0.3, 'I', -0.6000000) +
        "\n";
    text += finals_line(270701, 61587.0, 'I', 0.1, 0.3, 'I', 0.3980000) +
        "\n";
    text += finals_line(270702, 61588.0, 'I', 0.1, 0.3, 'I', 0.3960000) +
        "\n";
    const Eop_table table = Eop_table::from_finals(text);
    const auto before = table.lookup(at_mjd(61586.5));
    test::check(before && near(before->orientation.ut1_minus_utc, -0.601,
        1e-9), "half a day before the leap second the old count holds");
    const auto after = table.lookup(at_mjd(61587.0));
    test::check(after && near(after->orientation.ut1_minus_utc, 0.398,
        1e-12), "at the leap second the new count begins");
    const auto later = table.lookup(at_mjd(61587.5));
    test::check(later && near(later->orientation.ut1_minus_utc, 0.397,
        1e-9), "and holds after it");
}

// A file with no usable row, a missing day and days out of order are refused.
// Rows with no UT1 - UTC at the end are passed over, and a row with an unknown
// flag is passed over too, which leaves a gap that is refused.
void
test_refusals()
{
    bool threw = false;
    try {
        Eop_table::from_finals("not the file\n\n");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a file with no usable row is refused");
    // A missing day.
    std::string gap = finals_line(261201, 61375.0, 'I', 0.1, 0.3, 'I', -0.1) +
        "\n" + finals_line(261203, 61377.0, 'I', 0.1, 0.3, 'I', -0.1) + "\n";
    threw = false;
    try {
        Eop_table::from_finals(gap);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a missing day is refused");
    // Days out of order.
    std::string back = finals_line(261202, 61376.0, 'I', 0.1, 0.3, 'I',
        -0.1) + "\n" + finals_line(261201, 61375.0, 'I', 0.1, 0.3, 'I',
        -0.1) + "\n";
    threw = false;
    try {
        Eop_table::from_finals(back);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "days out of order are refused");
    // Rows the real file ends with: a date and no values. Passed over.
    std::string tail = invented_file() +
        "261205 61379.00                                           \n" +
        "261206 61380.00 P  0.130000 0.007000  0.338000 0.009000   \n";
    test::check_eq(Eop_table::from_finals(tail).rows().size(),
        std::size_t(4), "rows with no UT1 - UTC are passed over");
    // A flag that is neither I nor P.
    std::string odd = invented_file();
    odd[odd.find('\n') + 1 + 16] = 'X';
    test::check_eq(Eop_table::from_finals(
        odd.substr(0, odd.find('\n') + 1)).rows().size(), std::size_t(1),
        "the first row alone reads");
    threw = false;
    try {
        Eop_table::from_finals(odd);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw,
        "a row with an unknown flag is passed over, leaving a gap");
}

// When OBJ_TEST_FINALS names the real file: over 100 days, some measured, and
// every value of the usual size. Skipped otherwise.
void
test_real_file()
{
    const char *path = std::getenv("OBJ_TEST_FINALS");
    if (path == nullptr) {
        std::printf("skipped: OBJ_TEST_FINALS names no file\n");
        return;
    }
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    const Eop_table table = Eop_table::from_finals(text.str());
    test::check(table.rows().size() > 100, "over 100 days in the real file");
    test::check(table.last_measured_mjd() > table.rows().front().mjd_utc,
        "some of them measured");
    for (const Eop_row &row : table.rows()) {
        test::check(std::fabs(row.ut1_minus_utc) < 0.9 &&
            std::fabs(row.pole_x_arcsec) < 1.0 &&
            std::fabs(row.pole_y_arcsec) < 1.0, "values of the usual size");
    }
}

}  // namespace

// Runs the tests on invented files, and on the real file when OBJ_TEST_FINALS
// names it.
int
main()
{
    test_columns();
    test_full_width();
    test_between_days();
    test_leap_second();
    test_refusals();
    test_real_file();
    return test::test_result();
}
