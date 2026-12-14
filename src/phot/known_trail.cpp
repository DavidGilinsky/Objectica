// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/phot/known_trail.cpp
// Purpose:       The trail of an object of known motion on the detector,
//                its fit, and the fit on the sky. See known_trail.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "known_trail.hpp"

#include <algorithm>
#include <cmath>

namespace objectica {

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;

// East and north, in arcseconds, from the first place to the second.
void
step_on_sky(double ra_a, double dec_a, double ra_b, double dec_b,
    double &east, double &north)
{
    double d_ra = ra_b - ra_a;
    d_ra -= 360.0 * std::round(d_ra / 360.0);
    east = 3600.0 * d_ra * std::cos(0.5 * (dec_a + dec_b) * k_deg);
    north = 3600.0 * (dec_b - dec_a);
}

}  // namespace

// Projects the 2 ends of the segment and returns the pixel distance and
// direction between them. Not ok for a negative length, a place at a pole,
// or an end that has no image.
Trail_on_frame
trail_on_frame(const Sky_wcs &wcs, double ra_deg, double dec_deg,
    double pa_deg, double length_arcsec)
{
    Trail_on_frame out;
    const double cosine = std::cos(dec_deg * k_deg);
    if (!(length_arcsec >= 0.0) || !(cosine > 1e-6)) {
        return out;
    }
    const double half = 0.5 * length_arcsec / 3600.0;
    const double east = half * std::sin(pa_deg * k_deg);
    const double north = half * std::cos(pa_deg * k_deg);
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    if (!sky_to_pixel(wcs, ra_deg - east / cosine, dec_deg - north, x0,
        y0) || !sky_to_pixel(wcs, ra_deg + east / cosine, dec_deg + north,
        x1, y1)) {
        return out;
    }
    out.ok = true;
    out.length_px = std::hypot(x1 - x0, y1 - y0);
    out.angle_deg = std::atan2(y1 - y0, x1 - x0) / k_deg;
    return out;
}

// Starts a fit from the frame's shape at (x, y) with the trail's length
// and direction held; a negative length is taken as 0.
Fit_result
fit_known_trail(const Frame_view &frame, const Psf_field &psf, double x,
    double y, double flux, double length_px, double angle_deg)
{
    Fit_start start;
    start.x = x;
    start.y = y;
    start.flux = flux;
    start.shape = psf.shape_at(x, y);
    start.trail_length = std::max(length_px, 0.0);
    start.trail_angle_deg = angle_deg;
    Fit_options options;
    options.family = psf.family;
    options.free = k_free_position | k_free_flux;
    return fit_source(frame, start, options);
}

// Places the position on the sky and carries the pixel covariance through
// the local slopes of the solution.
Fit_on_sky
fit_on_sky(const Sky_wcs &wcs, double x, double y, double sigma_x,
    double sigma_y, double rho)
{
    Fit_on_sky out;
    pixel_to_sky(wcs, x, y, out.ra_deg, out.dec_deg);
    // How the sky moves for a step of 1 pixel each way, by differences
    // over half a pixel either side.
    double ra_a = 0.0;
    double dec_a = 0.0;
    double ra_b = 0.0;
    double dec_b = 0.0;
    double east_x = 0.0;
    double north_x = 0.0;
    double east_y = 0.0;
    double north_y = 0.0;
    pixel_to_sky(wcs, x - 0.5, y, ra_a, dec_a);
    pixel_to_sky(wcs, x + 0.5, y, ra_b, dec_b);
    step_on_sky(ra_a, dec_a, ra_b, dec_b, east_x, north_x);
    pixel_to_sky(wcs, x, y - 0.5, ra_a, dec_a);
    pixel_to_sky(wcs, x, y + 0.5, ra_b, dec_b);
    step_on_sky(ra_a, dec_a, ra_b, dec_b, east_y, north_y);
    const double cxx = sigma_x * sigma_x;
    const double cyy = sigma_y * sigma_y;
    const double cxy = rho * sigma_x * sigma_y;
    out.var_ra = east_x * east_x * cxx + east_y * east_y * cyy +
        2.0 * east_x * east_y * cxy;
    out.var_dec = north_x * north_x * cxx + north_y * north_y * cyy +
        2.0 * north_x * north_y * cxy;
    return out;
}

// Removes factor^2 x old_var from the total's square and puts factor^2 x
// new_var in its place; a negative new_var counts as 0.
double
exchange_fit_part(double total, double factor, double old_var,
    double new_var)
{
    const double f2 = factor * factor;
    const double rest = std::max(0.0, total * total - f2 * old_var);
    return std::sqrt(rest + f2 * std::max(new_var, 0.0));
}

}  // namespace objectica
