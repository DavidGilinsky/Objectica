// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          reference_catalog.cpp
// Purpose:       Proper motion to the date of a frame, separations on the sky,
//                and choosing the stars of a cone from catalog rows.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "reference_catalog.hpp"

#include <algorithm>
#include <cmath>

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_deg = k_pi / 180.0;
constexpr double k_mas = k_deg / 3.6e6;     // radians in 1 mas

}  // namespace

// The haversine formula; arguments and result in degrees.
double
angular_separation_deg(double ra1_deg, double dec1_deg, double ra2_deg,
    double dec2_deg)
{
    const double d1 = dec1_deg * k_deg;
    const double d2 = dec2_deg * k_deg;
    const double dra = (ra2_deg - ra1_deg) * k_deg;
    const double sin_dd = std::sin((d2 - d1) / 2.0);
    const double sin_dr = std::sin(dra / 2.0);
    const double h = sin_dd * sin_dd +
        std::cos(d1) * std::cos(d2) * sin_dr * sin_dr;
    return 2.0 * std::asin(std::sqrt(std::min(1.0, h))) / k_deg;
}

// 2000.0 at JD 2451545.0, with 365.25 days to a year.
double
julian_year(double jd)
{
    return 2000.0 + (jd - 2451545.0) / 365.25;
}

// Sets the star's flags, moves it by its proper motion over the years
// elapsed, and widens its uncertainties. A star with no proper motion
// keeps its catalog position and is flagged.
Reference_star
propagate(const Catalog_row &row, double epoch_year)
{
    Reference_star star;
    star.source_id = row.source_id;
    star.g_mag = row.g_mag;
    star.bp_mag = row.bp_mag;
    star.rp_mag = row.rp_mag;
    if (std::isnan(row.g_mag)) {
        star.flags |= k_ref_no_magnitude;
    }
    if (std::isnan(row.bp_mag) || std::isnan(row.rp_mag)) {
        star.flags |= k_ref_no_color;
    }
    if (row.duplicated) {
        star.flags |= k_ref_duplicated;
    }
    if (row.ruwe > k_ruwe_limit) {
        star.flags |= k_ref_poor_fit;
    }

    const double years = epoch_year - row.epoch_year;
    const bool moves = !std::isnan(row.pm_ra_mas_yr) &&
        !std::isnan(row.pm_dec_mas_yr);
    if (!moves) {
        star.flags |= k_ref_no_proper_motion;
        star.ra_deg = row.ra_deg;
        star.dec_deg = row.dec_deg;
        star.sigma_ra_mas = row.ra_error_mas;
        star.sigma_dec_mas = row.dec_error_mas;
        return star;
    }
    star.pm_ra_mas_yr = row.pm_ra_mas_yr;
    star.pm_dec_mas_yr = row.pm_dec_mas_yr;

    // The star's direction, and the unit vectors toward increasing right
    // ascension and declination at it. The motion is added in that plane
    // and the result brought back to unit length.
    const double ra = row.ra_deg * k_deg;
    const double dec = row.dec_deg * k_deg;
    const double sr = std::sin(ra);
    const double cr = std::cos(ra);
    const double sd = std::sin(dec);
    const double cd = std::cos(dec);
    const double east = row.pm_ra_mas_yr * years * k_mas;
    const double north = row.pm_dec_mas_yr * years * k_mas;
    const double x = cd * cr - sr * east - sd * cr * north;
    const double y = cd * sr + cr * east - sd * sr * north;
    const double z = sd + cd * north;
    double new_ra = std::atan2(y, x) / k_deg;
    if (new_ra < 0.0) {
        new_ra += 360.0;
    }
    star.ra_deg = new_ra;
    star.dec_deg = std::atan2(z, std::sqrt(x * x + y * y)) / k_deg;

    const double pm_ra_error =
        std::isnan(row.pm_ra_error) ? 0.0 : row.pm_ra_error;
    const double pm_dec_error =
        std::isnan(row.pm_dec_error) ? 0.0 : row.pm_dec_error;
    star.sigma_ra_mas = std::hypot(row.ra_error_mas, pm_ra_error * years);
    star.sigma_dec_mas = std::hypot(row.dec_error_mas, pm_dec_error * years);
    return star;
}

// Keeps rows within the magnitude limit, carries each to the request's
// date, keeps those inside the radius, and sorts by G magnitude (equal
// magnitudes by source identifier).
std::vector<Reference_star>
select_cone(const std::vector<Catalog_row> &rows, const Cone &request)
{
    std::vector<Reference_star> out;
    for (const Catalog_row &row : rows) {
        if (!(row.g_mag <= request.faintest)) {
            continue;
        }
        const Reference_star star = propagate(row, request.epoch_year);
        if (angular_separation_deg(request.ra_deg, request.dec_deg,
                star.ra_deg, star.dec_deg) <= request.radius_deg) {
            out.push_back(star);
        }
    }
    std::sort(out.begin(), out.end(),
        [](const Reference_star &a, const Reference_star &b) {
            if (a.g_mag != b.g_mag) {
                return a.g_mag < b.g_mag;
            }
            return a.source_id < b.source_id;
        });
    return out;
}

}  // namespace objectica
