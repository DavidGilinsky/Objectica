// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/planner_test.cpp
// Purpose:       Tests of the target planner: altitudes and the dark hours
//                against astropy, and the choice of targets on an invented
//                catalog.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The reference altitudes and twilight times are astropy 6.0.0's, made by
// evidence/m3/planner/scripts/reference.py for an invented site (latitude
// +31.5, longitude -111.25, 700 m) with no refraction. astropy's are
// apparent places; Objectica's leave out aberration (up to 0.006 degree)
// and take UT1 - UTC as 0 (under 0.004 degree), and its Sun comes from an
// approximate Earth (0.009 degree). Measured here: stars within 0.0052
// degree, the Sun within 0.0098, twilight within 41 seconds. The Moon is
// tested twice: its geometry on the tests' stand-in ephemeris, and, where
// OBJ_TEST_JPL names the folder of JPL's files, against astropy's Moon
// (its built-in series, good to a few arcseconds). Measured: altitude
// within 0.0018 degree, lit fraction within 0.0001, angle from a place
// within 0.0067 degree.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <cstring>
#include <string>
#include <vector>

#include "earth_approx.hpp"
#include "orbit_file.hpp"
#include "planner.hpp"
#include "precise.hpp"
#include "screening.hpp"
#include "stand_in_ephemeris.hpp"
#include "test_util.hpp"
#include "two_body.hpp"

using namespace objectica;

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_deg = k_pi / 180.0;

// The invented site of the astropy reference values: latitude +31.5,
// longitude -111.25 (east positive, both in radians here), 700 m.
Geodetic
invented_site()
{
    Geodetic site;
    site.east_longitude = -111.25 * k_deg;
    site.latitude = 31.5 * k_deg;
    site.height_m = 700.0;
    return site;
}

// The altitudes of 4 places on the sky at 4 instants must be within 0.015
// degree of astropy's, and the Sun's within 0.03. The zenith must be a unit
// vector, and from the Earth's north pole point at the pole of the sky.
void
test_altitude()
{
    const Geodetic site = invented_site();
    const Leap_table leap = Leap_table::built_in();
    const struct {
        const char *when;
        double ra;
        double dec;
        double altitude;
    } stars[] = {
        {"2026-03-20T05:00:00", 10.0, 20.0, -20.29774},
        {"2026-03-20T05:00:00", 150.0, -30.0, 27.80688},
        {"2026-03-20T05:00:00", 280.0, 60.0, 7.64457},
        {"2026-03-20T05:00:00", 83.6, 22.0, 38.35761},
        {"2026-06-21T09:30:00", 10.0, 20.0, 27.40476},
        {"2026-06-21T09:30:00", 150.0, -30.0, -64.74998},
        {"2026-06-21T09:30:00", 280.0, 60.0, 58.31986},
        {"2026-06-21T09:30:00", 83.6, 22.0, -25.88780},
        {"2026-12-12T03:15:00", 10.0, 20.0, 76.57736},
        {"2026-12-12T03:15:00", 150.0, -30.0, -49.05433},
        {"2026-12-12T03:15:00", 280.0, 60.0, 23.03980},
        {"2026-12-12T03:15:00", 83.6, 22.0, 31.43649},
        {"2030-01-01T12:00:00", 10.0, 20.0, -34.73103},
        {"2030-01-01T12:00:00", 150.0, -30.0, 25.60954},
        {"2030-01-01T12:00:00", 280.0, 60.0, 17.81260},
        {"2030-01-01T12:00:00", 83.6, 22.0, 14.63897},
    };
    double worst = 0.0;
    for (const auto &s : stars) {
        const double got = altitude_deg(site, *parse_utc(s.when), s.ra,
            s.dec, leap);
        worst = std::max(worst, std::fabs(got - s.altitude));
    }
    std::printf("stars: largest difference from astropy %.4f degree\n",
        worst);
    test::check(worst < 0.015, "16 altitudes within 0.015 degree of "
        "astropy's");
    const struct {
        const char *when;
        double altitude;
    } suns[] = {{"2026-03-20T05:00:00", -42.23547},
        {"2026-06-21T09:30:00", -27.65532},
        {"2026-12-12T03:15:00", -35.90835},
        {"2030-01-01T12:00:00", -29.98981}};
    worst = 0.0;
    for (const auto &s : suns) {
        worst = std::max(worst, std::fabs(sun_altitude_deg(site,
            *parse_utc(s.when), leap) - s.altitude));
    }
    std::printf("Sun: largest difference from astropy %.4f degree\n", worst);
    test::check(worst < 0.03, "the Sun's altitude within 0.03 degree of "
        "astropy's");

    // The zenith is a unit vector, and from the north pole of the Earth
    // it is the pole of the sky to within precession since 2000 (0.15
    // degree in 2026).
    Geodetic pole;
    pole.latitude = 90.0 * k_deg;
    const Vec3 up = zenith_of(pole, *parse_utc("2026-06-01T00:00:00"), leap);
    test::check(std::fabs(std::sqrt(up[0] * up[0] + up[1] * up[1] +
        up[2] * up[2]) - 1.0) < 1e-12 && up[2] > std::cos(0.2 * k_deg),
        "the zenith of the pole is the pole of the sky");
}

// Local noon must follow the longitude, and the dark hours (Sun 12 degrees
// down) of 3 nights must begin and end within 90 seconds of astropy's
// minutes. At latitude 70 there are none at midsummer, and 24 hours at
// midwinter under a limit of +5.
void
test_dark()
{
    const Geodetic site = invented_site();
    const Leap_table leap = Leap_table::built_in();
    // Local noon at longitude -111.25 is 12:00 + 7 h 25 min UTC.
    test::check_eq(format_utc(local_noon(site, 2026, 12, 12), 0),
        std::string("2026-12-12T19:25:00"), "local noon by the longitude");
    Geodetic east = site;
    east.east_longitude = 15.0 * k_deg;
    test::check_eq(format_utc(local_noon(east, 2026, 12, 12), 0),
        std::string("2026-12-12T11:00:00"), "east of Greenwich it is "
        "earlier");
    const struct {
        int month;
        int day;
        const char *start;
        const char *end;
    } nights[] = {{3, 20, "2026-03-21T02:30", "2026-03-21T12:34"},
        {6, 21, "2026-06-22T03:36", "2026-06-22T11:18"},
        {12, 12, "2026-12-13T01:20", "2026-12-13T13:18"}};
    for (const auto &n : nights) {
        const Dark_hours dark = dark_hours(site,
            local_noon(site, 2026, n.month, n.day), -12.0, leap);
        const double d_start = seconds_between(*parse_utc(std::string(
            n.start) + ":00"), dark.start);
        const double d_end = seconds_between(*parse_utc(std::string(n.end) +
            ":00"), dark.end);
        std::printf("night of %02d-%02d: starts %+.0f s, ends %+.0f s from "
            "astropy's minute\n", n.month, n.day, d_start, d_end);
        // astropy's times are the first and last whole minutes below the
        // limit, so each end may differ by a minute from the crossing.
        test::check(dark.any && std::fabs(d_start) <= 90.0 &&
            std::fabs(d_end) <= 90.0, "the dark hours of 2026-" +
            std::to_string(n.month) + "-" + std::to_string(n.day) +
            " within 90 seconds of astropy's");
        test::check(std::fabs(dark.hours - seconds_between(dark.start,
            dark.end) / 3600.0) < 1e-9, "the hours are the stretch's");
    }
    // Midsummer at latitude 70: the Sun never gets 12 degrees down.
    Geodetic north = site;
    north.latitude = 70.0 * k_deg;
    test::check(!dark_hours(north, local_noon(north, 2026, 6, 21), -12.0,
        leap).any, "no dark hours in the midnight sun");
    // Midwinter there, with a limit of +5: below it all 24 hours.
    const Dark_hours polar = dark_hours(north,
        local_noon(north, 2026, 12, 21), 5.0, leap);
    test::check(polar.any && std::fabs(polar.hours - 24.0) < 1e-9,
        "a Sun that never clears the limit gives 24 hours");
}

// An orbit record for a circle of 1.5 au in the ecliptic: the object is at
// longitude_rad (radians) at the epoch jd_tt, with absolute magnitude h, G
// of 0.15 and the MPC flags given.
Orbit_record
circular(const char *packed, double longitude_rad, double jd_tt, float h,
    std::uint16_t flags)
{
    Orbit_record r;
    std::memset(&r, 0, sizeof r);
    std::snprintf(r.packed, sizeof r.packed, "%s", packed);
    r.epoch_jd_tt = jd_tt;
    r.mean_anomaly = longitude_rad;
    r.semimajor_axis_au = 1.5;
    r.eccentricity = 0.0;
    r.mean_motion = k_gauss / (1.5 * std::sqrt(1.5));
    r.h = h;
    r.g = 0.15f;
    r.flags = flags;
    r.uncertainty = '0';
    return r;
}

// 7 invented objects on a December night, of which 2 are numbered near-Earth
// objects of the right brightness at opposition: only those 2 must be
// listed, in order of best time, with the magnitude, culmination, hours up
// and motion the geometry gives. Each option (names, other orbits,
// unnumbered, brightness, altitude, hours) must change the list as stated.
void
test_targets()
{
    const Geodetic site = invented_site();
    const Leap_table leap = Leap_table::built_in();
    const Utc_time noon = local_noon(site, 2026, 12, 12);
    const Dark_hours dark = dark_hours(site, noon, -12.0, leap);
    const Utc_time midnight = add_seconds(noon, 12.0 * 3600.0);
    const Julian_date jd = utc_julian_date(midnight);
    const double jd_tt = jd.day + jd.fraction + 69.184 / 86400.0;
    // The Earth's heliocentric longitude along the ecliptic at midnight:
    // an object in the ecliptic at that longitude, 1.5 au from the Sun,
    // is at opposition, 0.5 au away and at its highest near midnight.
    const Vec3 earth = approximate_earth(jd_tt);
    const double tilt = k_obliquity_iau76_arcsec / 3600.0 * k_deg;
    const double opposition = std::atan2(earth[1] * std::cos(tilt) +
        earth[2] * std::sin(tilt), earth[0]);
    const std::uint16_t neo = 0x0800;
    Orbit_catalog catalog;
    // V at opposition is H + 5 log10(1.5 x 0.5) = H - 0.62.
    catalog.records = {
        circular("01000", opposition, jd_tt, 17.5f, neo),         // wanted
        circular("01001", opposition + k_pi, jd_tt, 17.5f, neo),  // behind
                                                                  // the Sun
        circular("01002", opposition, jd_tt, 14.0f, neo),         // bright
        circular("01003", opposition, jd_tt, 20.0f, neo),         // faint
        circular("01004", opposition, jd_tt, 17.5f, 0),      // not near-Earth
        circular("K14Aa0A", opposition, jd_tt, 17.5f, neo),  // unnumbered
        circular("01005", opposition + 0.02, jd_tt, 17.5f, neo),  // wanted
    };
    Plan_options options;
    const std::vector<Target> got =
        plan_targets(catalog, site, dark, options, leap);
    test::check_eq(got.size(), std::size_t(2), "2 of 7 are targets");
    if (got.size() == 2) {
        const Target &t = got[0].index == 0 ? got[0] : got[1];
        test::check(got[0].index + got[1].index == 6,
            "the 2 wanted, and no other");
        std::printf("at opposition: V %.2f, altitude %.1f, %.1f hours, "
            "best %s, %.2f\"/min toward %.0f\n", t.at.v_mag, t.altitude_deg,
            t.hours, format_utc(t.best, 0).c_str(), t.rate_arcsec_per_min,
            t.pa_deg);
        // At exactly 0 phase that is 16.88. The H, G phase function is
        // steep there (0.15 magnitude by 1 degree), and the site and the
        // hour put the object a fraction of a degree from 0.
        test::check(t.at.v_mag > 17.5 - 0.63 && t.at.v_mag < 17.5 - 0.47,
            "V at opposition is H - 0.62, less the first of the phase "
            "function");
        test::check(std::fabs(seconds_between(midnight, t.best)) < 3600.0,
            "it stands highest within an hour of local midnight");
        // The ecliptic is at declination +23 there in December: the
        // meridian altitude is 90 - (31.5 - 23), about 81.
        test::check(t.altitude_deg > 78.0 && t.altitude_deg < 84.0,
            "it culminates near 81 degrees");
        test::check(t.hours > 7.0 && t.hours < dark.hours + 0.01,
            "it is above 30 degrees for most of the night");
        // 5.5 km/s slower than the Earth at 0.5 au: about 0.9 arcsecond
        // a minute, westward.
        test::check(t.rate_arcsec_per_min > 0.6 &&
            t.rate_arcsec_per_min < 1.2 && t.pa_deg > 240.0 &&
            t.pa_deg < 300.0, "it moves about 0.9 arcsecond a minute "
            "westward");
        test::check(got[0].best.ns <= got[1].best.ns,
            "in order of the best time");
    }
    // Only the objects named, under the other limits as well: 01005 is a
    // target and is kept; 01002 is too bright and is not, though named.
    Plan_options named;
    named.only = {"01005", "01002"};
    const std::vector<Target> few =
        plan_targets(catalog, site, dark, named, leap);
    test::check(few.size() == 1 && few[0].index == 6,
        "only the objects named, and of those only the ones within the "
        "limits");
    named.only = {"09999"};
    test::check_eq(plan_targets(catalog, site, dark, named, leap).size(),
        std::size_t(0), "an object the file does not hold is not listed");
    options.near_earth_only = false;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(3), "other orbits when asked for");
    options.numbered_only = false;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(4), "unnumbered objects when asked for");
    options.faintest_v = 20.0;
    options.brightest_v = 10.0;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(6), "wider limits take the bright and the faint; the "
        "one behind the Sun is never up in the dark");
    options.least_altitude_deg = 85.0;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(0), "nothing reaches 85 degrees");
    options.least_hours = 0.0;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(0), "nor with no least time asked");
    options.least_altitude_deg = 30.0;
    options.least_hours = 13.0;
    test::check_eq(plan_targets(catalog, site, dark, options, leap).size(),
        std::size_t(0), "nothing is up for 13 hours of a 12-hour night");
    Dark_hours none;
    test::check_eq(plan_targets(catalog, site, none, Plan_options(), leap)
        .size(), std::size_t(0), "no dark hours, no targets");
}

// The stand-in's Moon over 28 days from the invented site: its lit fraction
// must be the one its angle from the Sun gives, and its place within its
// parallax of the plane it moves in. Also holds exposure_for_trail to
// worked values and to refusing a seeing of 0.
void
test_moon_geometry()
{
    const Geodetic site = invented_site();
    const Leap_table leap = Leap_table::built_in();
    const test::Stand_in ephemeris;
    // The stand-in's Moon goes round the Earth in the plane z = 0, 0.00257
    // au out, once in 27.3 days. That plane is the equator's, and the
    // December Sun is 23 degrees south of it, so this Moon never comes
    // nearer the Sun or its opposite point than 23 degrees: its lit
    // fraction runs from 0.04 to 0.96. At each moment it must equal what
    // the angle between
    // Moon and Sun on the sky gives for a Sun far away:
    // (1 - cos elongation) / 2, to the Moon's distance over the Sun's.
    const Utc_time start = *parse_utc("2026-12-01T00:00:00");
    double least = 1.0;
    double most = 0.0;
    double worst = 0.0;
    double worst_dec = 0.0;
    double worst_distance = 0.0;
    bool ra_in_range = true;
    for (int hour = 0; hour < 28 * 24; hour += 3) {
        const Utc_time when = add_seconds(start, 3600.0 * hour);
        const Moon_at moon = moon_from(ephemeris, site, when, leap);
        least = std::min(least, moon.lit);
        most = std::max(most, moon.lit);
        ra_in_range = ra_in_range && moon.ra_deg >= 0.0 &&
            moon.ra_deg < 360.0;
        const Observer here = approximate_observer(when, &site, leap);
        const double sun_ra = std::atan2(-here.heliocentric_au[1],
            -here.heliocentric_au[0]) / k_deg;
        const double sun_dec = std::asin(-here.heliocentric_au[2] /
            std::sqrt(here.heliocentric_au[0] * here.heliocentric_au[0] +
            here.heliocentric_au[1] * here.heliocentric_au[1] +
            here.heliocentric_au[2] * here.heliocentric_au[2])) / k_deg;
        const double elongation = sky_separation_deg(moon.ra_deg,
            moon.dec_deg, sun_ra, sun_dec);
        worst = std::max(worst, std::fabs(moon.lit -
            0.5 * (1.0 - std::cos(elongation * k_deg))));
        // From the site the Moon is within its parallax, 1 degree, of
        // the plane it moves in, and within an Earth radius of its
        // distance.
        worst_dec = std::max(worst_dec, std::fabs(moon.dec_deg));
        worst_distance = std::max(worst_distance,
            std::fabs(moon.distance_au - 0.00257));
        if (hour == 0) {
            test::check(std::fabs(moon.altitude_deg - altitude_deg(site,
                when, moon.ra_deg, moon.dec_deg, leap)) < 1e-9,
                "the Moon's altitude is its place's altitude");
        }
    }
    std::printf("stand-in Moon: lit %.4f to %.4f, off the elongation's "
        "value by at most %.4f\n", least, most, worst);
    test::check(least > 0.03 && least < 0.05 && most > 0.95 &&
        most < 0.97, "over a month the stand-in's Moon runs from 0.04 to "
        "0.96 lit");
    test::check(worst < 0.004,
        "the lit fraction is the one the elongation gives");
    test::check(ra_in_range, "its right ascension stays in 0 to 360");
    test::check(worst_dec < 1.1 && worst_distance < 5.0e-5,
        "from the site it is within its parallax of where the Earth's "
        "center has it");

    // An exposure that trails 1 star width: 3 arcseconds at 6 a minute is
    // half a minute.
    test::check_eq(exposure_for_trail(6.0, 3.0, 1.0), 30.0,
        "30 seconds to trail 1 width");
    test::check_eq(exposure_for_trail(0.5, 3.0, 2.0), 720.0,
        "720 seconds for 2 widths at 0.5 arcsecond a minute");
    test::check(std::isinf(exposure_for_trail(0.0, 3.0, 1.0)),
        "no motion, no limit");
    bool threw = false;
    try {
        exposure_for_trail(1.0, 0.0, 1.0);
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    test::check(threw, "a seeing of 0 is refused");
}

// JPL's Moon against astropy's, from the invented site.
void
test_moon_jpl(const std::string &folder)
{
    const std::unique_ptr<Ephemeris> jpl = open_assist_ephemeris(
        folder + "/de440.bsp", folder + "/sb441-n16.bsp");
    const Geodetic site = invented_site();
    const Leap_table leap = Leap_table::built_in();
    const struct {
        const char *when;
        double altitude;
        double lit;
        double separation;      // from RA 83.6, Dec 22.0
    } rows[] = {{"2026-03-20T05:00:00", -27.8828, 0.0161, 70.661},
        {"2026-06-21T09:30:00", -31.4465, 0.4441, 88.983},
        {"2026-12-12T03:15:00", -6.9975, 0.0804, 151.310},
        {"2026-12-24T06:00:00", 68.0882, 0.9983, 12.084}};
    double d_alt = 0.0;
    double d_lit = 0.0;
    double d_sep = 0.0;
    for (const auto &row : rows) {
        const Moon_at moon =
            moon_from(*jpl, site, *parse_utc(row.when), leap);
        d_alt = std::max(d_alt, std::fabs(moon.altitude_deg - row.altitude));
        d_lit = std::max(d_lit, std::fabs(moon.lit - row.lit));
        d_sep = std::max(d_sep, std::fabs(sky_separation_deg(moon.ra_deg,
            moon.dec_deg, 83.6, 22.0) - row.separation));
    }
    std::printf("JPL's Moon against astropy's: altitude within %.4f "
        "degree, lit fraction within %.4f, separation within %.4f degree\n",
        d_alt, d_lit, d_sep);
    test::check(d_alt < 0.02, "the Moon's altitude within 0.02 degree");
    test::check(d_lit < 0.001, "its lit fraction within 0.001");
    test::check(d_sep < 0.02, "its angle from a place within 0.02 degree");
}

}  // namespace

// Runs the planner tests. The test of JPL's Moon runs only when OBJ_TEST_JPL
// names the folder of JPL's files and the build has ASSIST.
int
main()
{
    test_altitude();
    test_dark();
    test_targets();
    test_moon_geometry();
    const char *folder = std::getenv("OBJ_TEST_JPL");
    if (folder != nullptr && *folder != '\0' && assist_built_in()) {
        test_moon_jpl(folder);
    } else {
        std::printf("JPL Moon test skipped: OBJ_TEST_JPL is not set, or "
            "this build has no ASSIST\n");
    }
    return test::test_result();
}
