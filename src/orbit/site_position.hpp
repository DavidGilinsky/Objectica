// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          site_position.hpp
// Purpose:       Where an observing site is: from geodetic longitude,
//                latitude and height to a vector fixed to the Earth
//                (ITRS), and from there to its place in the celestial
//                axes (GCRS) at a UTC instant. Lengths are in meters and
//                angles in radians.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include "earth_orientation.hpp"
#include "rotation.hpp"
#include "time_scales.hpp"
#include "utc_time.hpp"

namespace objectica {

// The WGS 84 ellipsoid, which GPS positions refer to: equatorial radius
// in meters and flattening. USNO Circular 179, section 6.5.2.
constexpr double k_wgs84_radius_m = 6378137.0;
constexpr double k_wgs84_flattening = 1.0 / 298.257223563;

// A place by geodetic coordinates on WGS 84. The height is above the
// ellipsoid, which is not the height above mean sea level: the 2 differ
// by the geoid's height, tens of meters, and a GPS receiver may report
// either.
struct Geodetic {
    double east_longitude = 0.0;    // radians, east positive
    double latitude = 0.0;          // radians, north positive
    double height_m = 0.0;
};

// What the IERS measures of the Earth's rotation, for the instant wanted.
// Zeros are the values to use when none are at hand; what that costs is
// stated in earth_orientation.hpp.
struct Earth_orientation {
    double ut1_minus_utc = 0.0;     // seconds
    Polar_motion pole;
};

// The site's geocentric vector in the ITRS. Circular 179, equations 6.10
// and 6.11. Throws std::invalid_argument for a latitude beyond the poles,
// a height outside -1000 m to 100000 m, or a value that is not finite.
Vec3 geodetic_to_itrs(const Geodetic &site);

struct Site_position {
    Vec3 gcrs_m{};          // from the geocenter, in the GCRS axes
    Julian_date tt;         // the instant in TT
    int tai_minus_utc = 0;
    // False when the instant is later than the leap second table vouches
    // for; the caller should say so.
    bool leap_seconds_confirmed = false;
};

// The site's geocentric position in the GCRS at `utc`. Throws
// std::domain_error for an instant before 1972-01-01, where the leap
// second table has no value.
Site_position site_in_gcrs(const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds, const Earth_orientation &orientation);

}  // namespace objectica
