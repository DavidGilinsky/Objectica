// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          site_position_test.cpp
// Purpose:       Tests of a site's position: geodetic coordinates to an
//                Earth-fixed vector against ERFA and against JPL
//                Horizons, the site's place in the celestial axes against
//                ERFA, and the inputs that must be refused. The sites are
//                invented, but for 1 public survey telescope.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <stdexcept>
#include <string>

#include "erfa_reference.hpp"
#include "site_position.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// Largest difference from ERFA found at 7586 instants from 1990 to 2060:
// 0.11 m.
constexpr double k_gcrs_limit_m = 0.25;
// Both sides evaluate the same closed formula.
constexpr double k_itrs_limit_m = 1.0e-5;

// A site from east longitude and latitude in degrees (stored in radians)
// and height in meters.
Geodetic
site_of(double east_longitude_deg, double latitude_deg, double height_m)
{
    Geodetic site;
    site.east_longitude = east_longitude_deg * k_pi / 180.0;
    site.latitude = latitude_deg * k_pi / 180.0;
    site.height_m = height_m;
    return site;
}

// The distance between 2 points, in the vectors' unit.
double
distance(const Vec3 &a, const Vec3 &b)
{
    return norm({a[0] - b[0], a[1] - b[1], a[2] - b[2]});
}

// The Earth-fixed vector of every reference site must match ERFA's within
// 0.00001 m. On the equator at height 0 it is the equatorial radius, and at
// the pole the polar radius.
void
test_itrs_against_erfa()
{
    for (const erfa_reference::Site &s : erfa_reference::k_sites) {
        const Vec3 got = geodetic_to_itrs(site_of(s.east_longitude_deg,
            s.latitude_deg, s.height_m));
        test::check(distance(got, {s.x, s.y, s.z}) < k_itrs_limit_m,
            "ITRS vector at latitude " + std::to_string(s.latitude_deg));
    }
    // On the equator at height 0 the vector is the equatorial radius.
    const Vec3 equator = geodetic_to_itrs(site_of(0.0, 0.0, 0.0));
    test::check_eq(equator[0], k_wgs84_radius_m, "equatorial radius");
    // At the pole it is the polar radius, a (1 - f).
    const Vec3 pole = geodetic_to_itrs(site_of(0.0, 90.0, 0.0));
    test::check(std::fabs(pole[2] - k_wgs84_radius_m *
        (1.0 - k_wgs84_flattening)) < 1.0e-8, "polar radius");
}

// JPL Horizons, a source independent of ERFA, prints for the Mount Lemmon
// Survey (MPC code G96) both geodetic coordinates (249.2113 deg east,
// 32.4427201 deg, 2.75349 km) and the same place as distances from the
// rotation axis and from the equator (5390.20576 km and 3403.44132 km).
// Those figures are rounded to 0.01 m, and Horizons' ellipsoid has a
// polar radius it prints as 6356.752 km.
void
test_itrs_against_horizons()
{
    const Vec3 got = geodetic_to_itrs(site_of(249.2113, 32.4427201,
        2753.49));
    const double from_axis = std::hypot(got[0], got[1]);
    test::check(std::fabs(from_axis - 5390205.76) < 0.05,
        "distance from the axis as Horizons has it");
    test::check(std::fabs(got[2] - 3403441.32) < 0.05,
        "distance from the equator as Horizons has it");
}

// The first reference site in the celestial axes at every reference instant,
// with that instant's UT1 - UTC and pole, must match ERFA's rotation within
// 0.25 m, keep its distance from the geocenter, and report the leap seconds
// and whether the table vouches for them.
void
test_gcrs_against_erfa()
{
    const erfa_reference::Site &s = erfa_reference::k_sites[0];
    const Geodetic site = site_of(s.east_longitude_deg, s.latitude_deg,
        s.height_m);
    const Vec3 itrs = {s.x, s.y, s.z};
    const Leap_table leaps = Leap_table::built_in();
    for (int i = 0; i < erfa_reference::k_case_count; ++i) {
        const erfa_reference::Case &c = erfa_reference::k_cases[i];
        Utc_time utc;
        utc.ns = c.utc_ns;
        const std::string when = format_utc(utc, 1);
        Earth_orientation eo;
        eo.ut1_minus_utc = c.ut1_minus_utc;
        eo.pole.x = c.pole_x;
        eo.pole.y = c.pole_y;
        const Site_position got = site_in_gcrs(site, utc, leaps, eo);
        const Vec3 want = rotate(transpose(
            erfa_reference::k_celestial_to_terrestrial[i]), itrs);
        test::check(distance(got.gcrs_m, want) < k_gcrs_limit_m,
            "site in the celestial axes at " + when);
        test::check_eq(got.tai_minus_utc, c.tai_minus_utc,
            "leap seconds at " + when);
        // A rotation does not change the distance from the geocenter.
        test::check(std::fabs(norm(got.gcrs_m) - norm(itrs)) < 1.0e-6,
            "length kept at " + when);
        test::check(got.leap_seconds_confirmed ==
            (c.utc_ns < 1814400000LL * 1000000000LL),
            "leap second confirmation at " + when);
    }
}

// What ignoring the Earth's measured rotation costs, as the header of
// earth_orientation.hpp states it: 0.9 s of UT1 - UTC moves an equatorial
// site 419 m, and a pole 0.35 arcsecond away about 11 m.
void
test_cost_of_defaults()
{
    const Geodetic site = site_of(40.0, 0.0, 0.0);
    const Leap_table leaps = Leap_table::built_in();
    const Utc_time utc = *parse_utc("2026-03-01T05:00:00");
    const Vec3 plain = site_in_gcrs(site, utc, leaps,
        Earth_orientation()).gcrs_m;

    Earth_orientation late;
    late.ut1_minus_utc = 0.9;
    const double moved = distance(plain,
        site_in_gcrs(site, utc, leaps, late).gcrs_m);
    test::check(std::fabs(moved - 419.0) < 2.0,
        "0.9 s of UT1-UTC moves an equatorial site 419 m");

    Earth_orientation tilted;
    tilted.pole.x = 0.35 * k_arcsec;
    const Geodetic far_north = site_of(0.0, 60.0, 0.0);
    const double shifted = distance(
        site_in_gcrs(far_north, utc, leaps, Earth_orientation()).gcrs_m,
        site_in_gcrs(far_north, utc, leaps, tilted).gcrs_m);
    test::check(shifted > 5.0 && shifted < 11.0,
        "a pole 0.35 arcsecond away moves a site by meters");
}

// True when the call throws an exception of the type Error.
template <typename Error, typename Call>
bool
throws(Call call)
{
    try {
        call();
    } catch (const Error &) {
        return true;
    }
    return false;
}

// A latitude beyond the pole or in degrees, a height of 2000 km, a value
// that is not a number, and an instant before 1972 must each be refused.
void
test_refusals()
{
    test::check(throws<std::invalid_argument>([] {
        geodetic_to_itrs(site_of(10.0, 91.0, 0.0));
    }), "latitude beyond the pole");
    test::check(throws<std::invalid_argument>([] {
        Geodetic degrees;       // degrees given where radians are wanted
        degrees.latitude = 47.25;
        geodetic_to_itrs(degrees);
    }), "latitude in degrees");
    test::check(throws<std::invalid_argument>([] {
        geodetic_to_itrs(site_of(10.0, 45.0, 2.0e6));
    }), "height in the wrong unit");
    test::check(throws<std::invalid_argument>([] {
        geodetic_to_itrs(site_of(10.0, std::nan(""), 0.0));
    }), "a value that is not a number");
    test::check(throws<std::domain_error>([] {
        site_in_gcrs(site_of(10.0, 45.0, 0.0),
            *parse_utc("1965-06-01T00:00:00"), Leap_table::built_in(),
            Earth_orientation());
    }), "an instant before 1972");
}

}  // namespace

// Runs the site position tests: Earth-fixed vectors against ERFA and
// Horizons, the celestial axes against ERFA, the cost of the defaults, and
// the refusals.
int
main()
{
    test_itrs_against_erfa();
    test_itrs_against_horizons();
    test_gcrs_against_erfa();
    test_cost_of_defaults();
    test_refusals();
    return test::test_result();
}
