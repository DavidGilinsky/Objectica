// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection.cpp
// Purpose:       The tangent-plane projection between the sky and a flat
//                frame, and the linear plate solution built on it.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "projection.hpp"

#include <cmath>

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_rad = k_pi / 180.0;

}  // namespace

bool
tan_project(double ra0_deg, double dec0_deg, double ra_deg, double dec_deg,
    double &xi_deg, double &eta_deg)
{
    const double d_ra = (ra_deg - ra0_deg) * k_rad;
    const double sin0 = std::sin(dec0_deg * k_rad);
    const double cos0 = std::cos(dec0_deg * k_rad);
    const double sin_d = std::sin(dec_deg * k_rad);
    const double cos_d = std::cos(dec_deg * k_rad);
    const double cos_c = sin0 * sin_d + cos0 * cos_d * std::cos(d_ra);
    if (!(cos_c > 1.0e-9)) {
        return false;
    }
    xi_deg = cos_d * std::sin(d_ra) / cos_c / k_rad;
    eta_deg = (cos0 * sin_d - sin0 * cos_d * std::cos(d_ra)) / cos_c / k_rad;
    return true;
}

void
tan_deproject(double ra0_deg, double dec0_deg, double xi_deg, double eta_deg,
    double &ra_deg, double &dec_deg)
{
    const double xi = xi_deg * k_rad;
    const double eta = eta_deg * k_rad;
    const double sin0 = std::sin(dec0_deg * k_rad);
    const double cos0 = std::cos(dec0_deg * k_rad);
    const double along = cos0 - eta * sin0;
    double ra = ra0_deg + std::atan2(xi, along) / k_rad;
    ra = std::fmod(ra, 360.0);
    if (ra < 0.0) {
        ra += 360.0;
    }
    ra_deg = ra;
    dec_deg = std::atan2(sin0 + eta * cos0, std::hypot(xi, along)) / k_rad;
}

void
pixel_to_sky(const Linear_wcs &wcs, double x, double y, double &ra_deg,
    double &dec_deg)
{
    const double u = x - wcs.crpix_x;
    const double v = y - wcs.crpix_y;
    tan_deproject(wcs.crval_ra, wcs.crval_dec, wcs.cd11 * u + wcs.cd12 * v,
        wcs.cd21 * u + wcs.cd22 * v, ra_deg, dec_deg);
}

bool
sky_to_pixel(const Linear_wcs &wcs, double ra_deg, double dec_deg, double &x,
    double &y)
{
    double xi = 0.0;
    double eta = 0.0;
    const double det = wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21;
    if (det == 0.0 || !std::isfinite(det) || !tan_project(wcs.crval_ra,
            wcs.crval_dec, ra_deg, dec_deg, xi, eta)) {
        return false;
    }
    x = wcs.crpix_x + (wcs.cd22 * xi - wcs.cd12 * eta) / det;
    y = wcs.crpix_y + (wcs.cd11 * eta - wcs.cd21 * xi) / det;
    return true;
}

double
wcs_scale_arcsec(const Linear_wcs &wcs)
{
    return 3600.0 *
        std::sqrt(std::fabs(wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21));
}

double
wcs_rotation_deg(const Linear_wcs &wcs)
{
    // The y axis runs along (cd12, cd22): its east and north parts.
    return std::atan2(wcs.cd12, wcs.cd22) / k_rad;
}

bool
wcs_mirrored(const Linear_wcs &wcs)
{
    return wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21 > 0.0;
}

}  // namespace objectica
