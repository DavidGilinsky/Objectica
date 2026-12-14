// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection.cpp
// Purpose:       The tangent-plane projection between the sky and a flat
//                frame, the linear plate solution built on it, and the
//                polynomial distortion (SIP convention) on top of that.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "projection.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "small_solve.hpp"

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_rad = k_pi / 180.0;

}  // namespace

// Projects a place on the sky onto the plane tangent at (ra0, dec0). All
// in degrees.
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

// Takes a point of the tangent plane back to the sky. All in degrees.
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

// Applies the matrix to the pixel's offset from the reference pixel and
// deprojects the result.
void
pixel_to_sky(const Linear_wcs &wcs, double x, double y, double &ra_deg,
    double &dec_deg)
{
    const double u = x - wcs.crpix_x;
    const double v = y - wcs.crpix_y;
    tan_deproject(wcs.crval_ra, wcs.crval_dec, wcs.cd11 * u + wcs.cd12 * v,
        wcs.cd21 * u + wcs.cd22 * v, ra_deg, dec_deg);
}

// Projects the place and applies the inverse of the matrix.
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

// 3600 times the square root of the size of the matrix's determinant.
double
wcs_scale_arcsec(const Linear_wcs &wcs)
{
    return 3600.0 *
        std::sqrt(std::fabs(wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21));
}

// The angle of the y axis's east and north parts, by atan2.
double
wcs_rotation_deg(const Linear_wcs &wcs)
{
    // The y axis runs along (cd12, cd22): its east and north parts.
    return std::atan2(wcs.cd12, wcs.cd22) / k_rad;
}

// True when the matrix's determinant is positive.
bool
wcs_mirrored(const Linear_wcs &wcs)
{
    return wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21 > 0.0;
}

// Fills `out` with the monomials, each degree from the one before.
void
poly_basis(int order, double u, double v, double *out)
{
    // Row d holds u^d, u^(d-1) v, ..., v^d: each from the row before.
    out[0] = 1.0;
    for (int d = 1; d <= order; ++d) {
        const int row = d * (d + 1) / 2;
        const int before = (d - 1) * d / 2;
        for (int q = 0; q < d; ++q) {
            out[row + q] = out[before + q] * u;
        }
        out[row + d] = out[before + d - 1] * v;
    }
}

// Adds the distortion polynomials' terms of degree 2 and up to (u, v).
// The offsets come back unchanged when the order is under 2.
void
sip_forward(const Sky_wcs &wcs, double u, double v, double &big_u,
    double &big_v)
{
    big_u = u;
    big_v = v;
    if (wcs.order < 2) {
        return;
    }
    double basis[21];
    poly_basis(wcs.order, u, v, basis);
    for (int k = 3; k < poly_terms(wcs.order); ++k) {
        big_u += wcs.a[static_cast<std::size_t>(k)] * basis[k];
        big_v += wcs.b[static_cast<std::size_t>(k)] * basis[k];
    }
}

// Inverts sip_forward by putting the last answer back in, 50 times at
// most. False when it has not settled to 1.0e-7 pixel by then or a value
// stops being finite.
bool
sip_reverse(const Sky_wcs &wcs, double big_u, double big_v, double &u,
    double &v)
{
    u = big_u;
    v = big_v;
    if (wcs.order < 2) {
        return true;
    }
    // The distortion is a small part of the offset, so putting the last
    // answer back in closes on the true one quickly.
    for (int i = 0; i < 50; ++i) {
        double got_u = 0.0;
        double got_v = 0.0;
        sip_forward(wcs, u, v, got_u, got_v);
        const double du = big_u - got_u;
        const double dv = big_v - got_v;
        u += du;
        v += dv;
        if (!std::isfinite(u) || !std::isfinite(v)) {
            return false;
        }
        if (std::fabs(du) < 1.0e-7 && std::fabs(dv) < 1.0e-7) {
            return true;
        }
    }
    return false;
}

// Distorts the pixel's offset, then applies the linear solution.
void
pixel_to_sky(const Sky_wcs &wcs, double x, double y, double &ra_deg,
    double &dec_deg)
{
    double big_u = 0.0;
    double big_v = 0.0;
    sip_forward(wcs, x - wcs.linear.crpix_x, y - wcs.linear.crpix_y, big_u,
        big_v);
    pixel_to_sky(wcs.linear, wcs.linear.crpix_x + big_u,
        wcs.linear.crpix_y + big_v, ra_deg, dec_deg);
}

// The linear solution's pixel first, then the distortion inverted.
bool
sky_to_pixel(const Sky_wcs &wcs, double ra_deg, double dec_deg, double &x,
    double &y)
{
    double flat_x = 0.0;
    double flat_y = 0.0;
    if (!sky_to_pixel(wcs.linear, ra_deg, dec_deg, flat_x, flat_y)) {
        return false;
    }
    double u = 0.0;
    double v = 0.0;
    if (!sip_reverse(wcs, flat_x - wcs.linear.crpix_x,
            flat_y - wcs.linear.crpix_y, u, v)) {
        return false;
    }
    x = wcs.linear.crpix_x + u;
    y = wcs.linear.crpix_y + v;
    return true;
}

// Least squares over a 41 by 41 grid of pixels, checked on a 98 by 98
// grid. The old reverse terms are cleared first. Returns not-a-number
// when the system cannot be solved, leaving the reverse order 0.
double
fit_sip_reverse(Sky_wcs &wcs, int width, int height)
{
    wcs.inverse_order = 0;
    wcs.ap.fill(0.0);
    wcs.bp.fill(0.0);
    if (wcs.order < 2 || width < 2 || height < 2) {
        return 0.0;
    }
    const int order = std::min(wcs.order + 2, k_sip_max_inverse);
    const int n = poly_terms(order);
    // Offsets in units of the half diagonal, to keep the sums of like size.
    const double unit = 0.5 * std::hypot(width, height);
    std::vector<double> normal(static_cast<std::size_t>(n * n), 0.0);
    std::vector<double> rhs_u(static_cast<std::size_t>(n), 0.0);
    std::vector<double> rhs_v(static_cast<std::size_t>(n), 0.0);
    double basis[28];
    constexpr int k_grid = 40;
    for (int j = 0; j <= k_grid; ++j) {
        for (int i = 0; i <= k_grid; ++i) {
            const double u = (width - 1.0) * i / k_grid - wcs.linear.crpix_x;
            const double v =
                (height - 1.0) * j / k_grid - wcs.linear.crpix_y;
            double big_u = 0.0;
            double big_v = 0.0;
            sip_forward(wcs, u, v, big_u, big_v);
            poly_basis(order, big_u / unit, big_v / unit, basis);
            for (int a = 0; a < n; ++a) {
                for (int b = 0; b < n; ++b) {
                    normal[static_cast<std::size_t>(a * n + b)] +=
                        basis[a] * basis[b];
                }
                rhs_u[static_cast<std::size_t>(a)] += basis[a] * (u - big_u);
                rhs_v[static_cast<std::size_t>(a)] += basis[a] * (v - big_v);
            }
        }
    }
    if (!cholesky_factor(normal, n)) {
        return std::nan("");
    }
    cholesky_solve(normal, n, rhs_u);
    cholesky_solve(normal, n, rhs_v);
    for (int d = 0; d <= order; ++d) {
        for (int q = 0; q <= d; ++q) {
            const std::size_t k =
                static_cast<std::size_t>(poly_index(d - q, q));
            wcs.ap[k] = rhs_u[k] / std::pow(unit, d);
            wcs.bp[k] = rhs_v[k] / std::pow(unit, d);
        }
    }
    wcs.inverse_order = order;

    // How well they do between the points fitted.
    double worst = 0.0;
    constexpr int k_fine = 97;
    for (int j = 0; j <= k_fine; ++j) {
        for (int i = 0; i <= k_fine; ++i) {
            const double u = (width - 1.0) * i / k_fine - wcs.linear.crpix_x;
            const double v =
                (height - 1.0) * j / k_fine - wcs.linear.crpix_y;
            double big_u = 0.0;
            double big_v = 0.0;
            sip_forward(wcs, u, v, big_u, big_v);
            poly_basis(order, big_u, big_v, basis);
            double back_u = big_u;
            double back_v = big_v;
            for (int k = 0; k < n; ++k) {
                back_u += wcs.ap[static_cast<std::size_t>(k)] * basis[k];
                back_v += wcs.bp[static_cast<std::size_t>(k)] * basis[k];
            }
            worst = std::max(worst, std::hypot(back_u - u, back_v - v));
        }
    }
    return worst;
}

// The largest distance between (u, v) and (U, V) over a 41 by 41 grid of
// the frame's pixels.
double
sip_largest_shift(const Sky_wcs &wcs, int width, int height)
{
    double worst = 0.0;
    constexpr int k_grid = 40;
    for (int j = 0; j <= k_grid; ++j) {
        for (int i = 0; i <= k_grid; ++i) {
            const double u = (width - 1.0) * i / k_grid - wcs.linear.crpix_x;
            const double v =
                (height - 1.0) * j / k_grid - wcs.linear.crpix_y;
            double big_u = 0.0;
            double big_v = 0.0;
            sip_forward(wcs, u, v, big_u, big_v);
            worst = std::max(worst, std::hypot(big_u - u, big_v - v));
        }
    }
    return worst;
}

}  // namespace objectica
