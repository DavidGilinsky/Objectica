// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/orbit/planner.hpp
// Purpose:       Which catalogued minor planets a site can observe on a
//                night: how high a place on the sky stands, the dark
//                hours, and the objects of a wanted brightness that are
//                high enough for long enough.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// What it is for: choosing targets, first for the observatory code
// application, which wants numbered near-Earth asteroids "fainter than
// 16th magnitude" (the MPC's page on observatory codes).
//
// Method. The site's zenith in the axes of the star catalog is the
// difference of the site's place (site_position.hpp) at 2 heights, so the
// Earth's rotation, precession and nutation are the ones already tested
// there. A direction's altitude is the angle between it and the horizon
// that zenith defines. The Sun's direction comes from the approximate
// Earth (earth_approx.hpp, good to 0.00015 au, which is 31 arcseconds).
// Objects are placed by two-body motion (screening.hpp), so a place here
// is a screening place: arcseconds to arcminutes for most, and up to a
// degree for a near-Earth object passing close. It is good enough to say
// whether an object is up, and not to point a telescope at a close one;
// the command refines the list it prints with the precise prediction.
//
// Accuracy, measured against astropy (tests/planner_test.cpp, values
// from evidence/m3/planner/scripts/reference.py): see the test's header.
// No refraction is applied, so an altitude is the true one; near the
// horizon the apparent one is up to half a degree higher. UT1 - UTC is
// taken as 0, which moves an altitude by under 0.004 degree.
//
// The Moon comes from JPL's files through the Ephemeris interface
// (moon_from), so it is there only when they are: its place from the
// site, how high it stands, and how much of its disc is lit, which is
// geometry alone ((1 + cos i) / 2 for the angle i at the Moon between
// the Sun and the observer). How much it brightens the sky is not
// modeled; the command keeps targets a stated angle from it while it is
// up, and no more.
//
// Not considered: twilight beyond the Sun's altitude, the horizon's
// obstructions, weather, and how crowded the star field is.
//
// Units: angles in degrees unless a name says radians; times UTC.
#pragma once

#include <string>
#include <vector>

#include "orbit_file.hpp"
#include "precise.hpp"
#include "screening.hpp"
#include "site_position.hpp"
#include "time_scales.hpp"
#include "utc_time.hpp"

namespace objectica {

// The unit vector toward a site's zenith (the normal to the ellipsoid) in
// the axes of the star catalog at that instant.
Vec3 zenith_of(const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds);

// How high a place on the sky (ICRF right ascension and declination)
// stands above the true horizon, -90 to 90. No refraction.
double altitude_deg(const Geodetic &site, Utc_time utc, double ra_deg,
    double dec_deg, const Leap_table &leap_seconds);

// How high the Sun stands above the true horizon, in degrees, its direction
// taken from the approximate Earth. No refraction.
double sun_altitude_deg(const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds);

// Noon by the site's longitude (mean solar time, not a time zone) on a
// calendar date, as UTC.
Utc_time local_noon(const Geodetic &site, int year, int month, int day);

struct Dark_hours {
    bool any = false;
    Utc_time start;         // the Sun goes below the limit
    Utc_time end;           // and comes above it again
    double hours = 0.0;
};

// The stretch between a noon and the next in which the Sun is below
// `sun_limit_deg` (as -12), found to the minute. A site where the Sun
// never gets that low that night has none; where it never rises above,
// the whole 24 hours.
Dark_hours dark_hours(const Geodetic &site, Utc_time noon,
    double sun_limit_deg, const Leap_table &leap_seconds);

// The Moon as a site sees it at an instant. Its place is geometric (no
// light-time, 1.3 seconds, in which it moves 0.7 arcsecond).
struct Moon_at {
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double altitude_deg = 0.0;      // true, no refraction
    double lit = 0.0;               // fraction of the disc, 0 to 1
    double distance_au = 0.0;       // from the site
};

// The Moon from a site at a UTC instant, by the ephemeris's Moon and Sun, with
// UT1 - UTC and the pole taken as 0. Throws as precise_observer does:
// std::domain_error before 1972, std::out_of_range outside the ephemeris.
Moon_at moon_from(const Ephemeris &ephemeris, const Geodetic &site,
    Utc_time utc, const Leap_table &leap_seconds);

// The longest exposure in which an object moving at that rate trails no
// more than `widths` star widths: 60 x widths x seeing / rate seconds.
// Beyond about 1 width a longer exposure spreads the object's light
// along the trail and gains it nothing against the sky. Infinite for an
// object that does not move.
double exposure_for_trail(double rate_arcsec_per_min, double seeing_arcsec,
    double widths);

struct Plan_options {
    double brightest_v = 16.0;      // objects brighter are left out
    double faintest_v = 18.0;       // and objects fainter
    double least_altitude_deg = 30.0;
    double least_hours = 1.0;       // above that altitude, in the dark
    double step_minutes = 10.0;
    bool near_earth_only = true;
    bool numbered_only = true;
    // When not empty, only objects with these packed designations are
    // considered, under every other limit as well.
    std::vector<std::string> only;
    unsigned threads = 0;           // 0: as many as allowed
};

struct Target {
    long index = 0;                 // into the catalog's records
    Utc_time best;                  // when it stands highest in the dark
    Sky_prediction at;              // its screening place then
    double altitude_deg = 0.0;      // then
    double hours = 0.0;             // above the least altitude, in the dark
    double rate_arcsec_per_min = 0.0;
    double pa_deg = 0.0;
};

// The objects of the wanted kind and brightness that stand above the
// least altitude for at least the least hours of the dark stretch, in
// order of the time each stands highest.
std::vector<Target> plan_targets(const Orbit_catalog &catalog,
    const Geodetic &site, const Dark_hours &dark, const Plan_options &options,
    const Leap_table &leap_seconds);

}  // namespace objectica
