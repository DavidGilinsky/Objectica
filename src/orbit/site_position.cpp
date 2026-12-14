// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          site_position.cpp
// Purpose:       Geodetic coordinates to an Earth-fixed vector, and that
//                vector's place in the celestial axes at a UTC instant.
//                Sources are named in site_position.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "site_position.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

namespace objectica {

// The site's Earth-fixed vector in meters from its coordinates on WGS 84.
// Throws std::invalid_argument for a value that is out of range or not finite.
Vec3
geodetic_to_itrs(const Geodetic &site)
{
    if (!std::isfinite(site.east_longitude) ||
        !std::isfinite(site.latitude) || !std::isfinite(site.height_m)) {
        throw std::invalid_argument("site: a coordinate is not finite");
    }
    if (std::fabs(site.latitude) > k_pi / 2.0) {
        throw std::invalid_argument("site: latitude beyond the poles "
            "(is it in radians?)");
    }
    if (site.height_m < -1000.0 || site.height_m > 100000.0) {
        throw std::invalid_argument("site: height outside -1000 m to "
            "100000 m (is it in meters?)");
    }
    // Equation 6.11.
    const double sin_lat = std::sin(site.latitude);
    const double cos_lat = std::cos(site.latitude);
    const double one_minus_f = 1.0 - k_wgs84_flattening;
    const double c = 1.0 / std::sqrt(cos_lat * cos_lat +
        one_minus_f * one_minus_f * sin_lat * sin_lat);
    const double s = one_minus_f * one_minus_f * c;
    // Equation 6.10.
    const double in_equator = (k_wgs84_radius_m * c + site.height_m) *
        cos_lat;
    return {in_equator * std::cos(site.east_longitude),
        in_equator * std::sin(site.east_longitude),
        (k_wgs84_radius_m * s + site.height_m) * sin_lat};
}

// The site's Earth-fixed vector turned to the GCRS at the instant, with the TT
// date and the leap second count used. Throws std::domain_error when the leap
// second table has no value.
Site_position
site_in_gcrs(const Geodetic &site, Utc_time utc,
    const Leap_table &leap_seconds, const Earth_orientation &orientation)
{
    const std::optional<Tai_utc> leap = leap_seconds.lookup(utc);
    if (!leap) {
        throw std::domain_error("site position: no leap second value for "
            "an instant before 1972-01-01");
    }
    Site_position out;
    out.tai_minus_utc = leap->seconds;
    out.leap_seconds_confirmed = leap->confirmed;
    out.tt = tt_from_utc(utc, leap->seconds);
    const Julian_date ut1 = ut1_from_utc(utc, orientation.ut1_minus_utc);
    const Mat3 to_gcrs = terrestrial_to_celestial(out.tt, ut1,
        orientation.pole);
    out.gcrs_m = rotate(to_gcrs, geodetic_to_itrs(site));
    return out;
}

}  // namespace objectica
