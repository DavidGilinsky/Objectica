// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          earth_orientation_test.cpp
// Purpose:       Tests of the Earth's orientation: obliquity, frame bias,
//                precession, nutation, the rotation angle, sidereal time
//                and the whole Earth-fixed to celestial rotation against
//                ERFA; sidereal time against JPL Horizons; and that every
//                matrix is a rotation.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <string>

#include "earth_orientation.hpp"
#include "erfa_reference.hpp"
#include "test_util.hpp"
#include "time_scales.hpp"

using namespace objectica;

namespace {

// Limits in radians, each beside the largest difference from ERFA found
// at 7586 instants from 1990 to 2060. Nutation and what depends on it
// differ by the 1320 small terms left out; the rest should agree to
// rounding.
constexpr double k_obliquity_limit = 1.0e-9 * k_arcsec;    // found 0
constexpr double k_bias_limit = 1.0e-6 * k_arcsec;
constexpr double k_precession_limit = 1.0e-6 * k_arcsec;   // found 1.1e-7"
constexpr double k_dpsi_limit = 0.012 * k_arcsec;          // found 0.0099"
constexpr double k_deps_limit = 0.005 * k_arcsec;          // found 0.0035"
constexpr double k_era_limit = 1.0e-6 * k_arcsec;          // found 1.5e-8"
constexpr double k_gast_limit = 0.012 * k_arcsec;          // found 0.0090"
constexpr double k_matrix_limit = 0.012 * k_arcsec;

// The difference between 2 angles in radians, taken the short way round the
// circle.
double
angle_between(double a, double b)
{
    const double d = std::fabs(std::fmod(a - b, k_two_pi));
    return std::fmin(d, k_two_pi - d);
}

// The largest absolute difference between elements of 2 matrices.
double
largest_difference(const Mat3 &a, const Mat3 &b)
{
    double worst = 0.0;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            worst = std::fmax(worst, std::fabs(a[i][j] - b[i][j]));
        }
    }
    return worst;
}

// A rotation's transpose is its inverse and its determinant is +1.
bool
is_rotation(const Mat3 &m)
{
    const Mat3 identity = {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0},
        {0.0, 0.0, 1.0}}};
    const double det =
        m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
        m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
        m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    return largest_difference(multiply(m, transpose(m)), identity) <
        1.0e-14 && std::fabs(det - 1.0) < 1.0e-14;
}

// A reference case's TT as a 2-part Julian date.
Julian_date
tt_of(const erfa_reference::Case &c)
{
    Julian_date tt;
    tt.day = c.tt_day;
    tt.fraction = c.tt_fraction;
    return tt;
}

// A quarter turn about each axis carries the expected old axis onto the
// expected new one: the matrices turn the axes, not the vector.
void
test_elementary_rotations()
{
    // Circular 179, page xiii: a positive turn of the axes about z by a
    // quarter carries the old y axis onto the new x axis.
    const Vec3 y = {0.0, 1.0, 0.0};
    const Vec3 turned = rotate(rotation_z(k_pi / 2.0), y);
    test::check(std::fabs(turned[0] - 1.0) < 1.0e-15 &&
        std::fabs(turned[1]) < 1.0e-15, "R3 turns the axes, not the vector");
    const Vec3 z = {0.0, 0.0, 1.0};
    const Vec3 about_x = rotate(rotation_x(k_pi / 2.0), z);
    test::check(std::fabs(about_x[1] - 1.0) < 1.0e-15, "R1");
    const Vec3 x = {1.0, 0.0, 0.0};
    const Vec3 about_y = rotate(rotation_y(k_pi / 2.0), x);
    test::check(std::fabs(about_y[2] - 1.0) < 1.0e-15, "R2");
}

// At every reference instant the obliquity, precession, nutation, Earth
// rotation angle, mean and apparent sidereal time, and the Earth-fixed to
// celestial rotation agree with ERFA's values within the limits above, and
// every matrix is a rotation.
void
test_against_erfa()
{
    test::check(largest_difference(frame_bias_matrix(),
        erfa_reference::k_bias) < k_bias_limit, "frame bias");
    test::check(is_rotation(frame_bias_matrix()), "frame bias is a rotation");

    for (int i = 0; i < erfa_reference::k_case_count; ++i) {
        const erfa_reference::Case &c = erfa_reference::k_cases[i];
        Utc_time utc;
        utc.ns = c.utc_ns;
        const std::string when = format_utc(utc, 1);
        const Julian_date tt = tt_of(c);
        const Julian_date ut1 = ut1_from_utc(utc, c.ut1_minus_utc);
        const double t = centuries_since_j2000(tt);

        test::check(std::fabs(mean_obliquity(t) - c.obliquity) <
            k_obliquity_limit, "obliquity at " + when);

        const Mat3 precession = precession_matrix(t);
        test::check(largest_difference(precession,
            erfa_reference::k_precession[i]) < k_precession_limit,
            "precession at " + when);
        test::check(is_rotation(precession),
            "precession is a rotation at " + when);

        const Nutation n = nutation(t);
        test::check(std::fabs(n.dpsi - c.dpsi) < k_dpsi_limit,
            "nutation in longitude at " + when);
        test::check(std::fabs(n.deps - c.deps) < k_deps_limit,
            "nutation in obliquity at " + when);
        test::check(is_rotation(nutation_matrix(t, n)),
            "nutation is a rotation at " + when);

        test::check(angle_between(earth_rotation_angle(ut1), c.era) <
            k_era_limit, "Earth rotation angle at " + when);
        test::check(angle_between(greenwich_mean_sidereal_time(ut1, t),
            c.gmst) < k_era_limit, "mean sidereal time at " + when);
        test::check(angle_between(greenwich_apparent_sidereal_time(ut1, t),
            c.gast) < k_gast_limit, "apparent sidereal time at " + when);

        Polar_motion pole;
        pole.x = c.pole_x;
        pole.y = c.pole_y;
        const Mat3 to_gcrs = terrestrial_to_celestial(tt, ut1, pole);
        test::check(largest_difference(transpose(to_gcrs),
            erfa_reference::k_celestial_to_terrestrial[i]) < k_matrix_limit,
            "Earth-fixed to celestial rotation at " + when);
        test::check(is_rotation(to_gcrs),
            "that rotation is a rotation at " + when);
    }
}

// The Earth rotation angle gains 0.00273781191135448 turn in 1 day of UT1, and
// is the same however the Julian date is split in 2.
void
test_rotation_rate()
{
    // Circular 179, equation 2.10: in 1 day of UT1 the Earth turns
    // 1.00273781191135448 times.
    Julian_date a;
    a.day = 2460000.5;
    a.fraction = 0.25;
    Julian_date b = a;
    b.day += 1.0;
    const double advance = angle_between(earth_rotation_angle(b),
        earth_rotation_angle(a));
    test::check(std::fabs(advance - 0.00273781191135448 * k_two_pi) <
        1.0e-12, "the Earth rotation angle gains 0.0027378 turn a day");

    // The angle is the same however the date is split in 2.
    Julian_date split;
    split.day = 2460000.0;
    split.fraction = 0.75;
    test::check(angle_between(earth_rotation_angle(a),
        earth_rotation_angle(split)) < 1.0e-11, "split of the date");
}

// JPL Horizons, a source independent of ERFA: the local apparent sidereal
// time it printed for the Mount Lemmon Survey (MPC code G96), whose east
// longitude it gives as 249.2113 degrees. That longitude is rounded to
// 0.0001 degree, which is 0.024 s of time and sets the limit; the test
// catches a wrong sign, a wrong time scale or a missing term, not a
// small error.
void
test_sidereal_time_against_horizons()
{
    struct Row {
        const char *utc;
        double last_hours;      // as Horizons printed it
    };
    const Row rows[] = {
        {"2026-12-12T03:17:30.000", 1.2955093423},
        {"2026-12-14T07:42:11.500", 5.8505370897},
    };
    const double east_longitude = 249.2113 * k_pi / 180.0;
    const double ut1_minus_utc = -0.1006846;    // USNO, 2026-12-11
    const double limit = 0.03 * k_two_pi / 86400.0;     // 0.03 s of time
    const Leap_table leaps = Leap_table::built_in();
    for (const Row &row : rows) {
        const Utc_time utc = *parse_utc(row.utc);
        const Julian_date tt = tt_from_utc(utc, leaps.lookup(utc)->seconds);
        const Julian_date ut1 = ut1_from_utc(utc, ut1_minus_utc);
        const double last = greenwich_apparent_sidereal_time(ut1,
            centuries_since_j2000(tt)) + east_longitude;
        test::check(angle_between(last, row.last_hours * k_two_pi / 24.0) <
            limit, std::string("sidereal time as Horizons has it at ") +
            row.utc);
    }
}

}  // namespace

// Runs the tests of the rotations, of the Earth's orientation against ERFA's
// values, and of sidereal time against Horizons. Takes no arguments.
int
main()
{
    test_elementary_rotations();
    test_against_erfa();
    test_rotation_rate();
    test_sidereal_time_against_horizons();
    return test::test_result();
}
