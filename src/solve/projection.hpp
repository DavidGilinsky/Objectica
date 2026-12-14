// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection.hpp
// Purpose:       The tangent-plane projection between the sky and a flat
//                frame, the linear plate solution built on it, and the
//                polynomial distortion (SIP convention) on top of that.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <array>

namespace objectica {

// The tangent-plane (gnomonic) projection about a point of the sky: the
// projection FITS calls TAN. `xi` grows to the east and `eta` to the north,
// both in degrees, and both are 0 at the tangent point. Returns false for
// a place 90 degrees or more from the tangent point, which has no image.
bool tan_project(double ra0_deg, double dec0_deg, double ra_deg,
    double dec_deg, double &xi_deg, double &eta_deg);

// The reverse: the place on the sky of a point of the tangent plane. All
// in degrees; the right ascension returned is in [0, 360).
void tan_deproject(double ra0_deg, double dec0_deg, double xi_deg,
    double eta_deg, double &ra_deg, double &dec_deg);

// A linear plate solution: the tangent point on the sky, the frame pixel
// that images it, and the matrix from pixel offsets to degrees on the
// tangent plane. Pixels are counted as everywhere in Objectica: (0, 0) is
// the center of the first stored pixel, so a FITS CRPIX is 1 more.
struct Linear_wcs {
    double crval_ra = 0.0;      // degrees
    double crval_dec = 0.0;
    double crpix_x = 0.0;
    double crpix_y = 0.0;
    double cd11 = 0.0;          // xi per pixel of x, degrees
    double cd12 = 0.0;          // xi per pixel of y
    double cd21 = 0.0;          // eta per pixel of x
    double cd22 = 0.0;          // eta per pixel of y
};

// The place on the sky, in degrees, of frame pixel (x, y).
void pixel_to_sky(const Linear_wcs &wcs, double x, double y, double &ra_deg,
    double &dec_deg);

// False when the place has no image, or the matrix cannot be inverted.
bool sky_to_pixel(const Linear_wcs &wcs, double ra_deg, double dec_deg,
    double &x, double &y);

// In familiar terms. The scale is the square root of the area of sky 1
// pixel covers, in arcseconds. The rotation is the direction the frame's
// y axis points on the sky, in degrees from north through east. A frame is
// mirrored when east is clockwise from north as stored, x to the right and
// y upward; an unmirrored frame shows the sky as it is seen, east
// counterclockwise from north.
double wcs_scale_arcsec(const Linear_wcs &wcs);
// The direction of the frame's y axis, degrees from north through east,
// from -180 to 180.
double wcs_rotation_deg(const Linear_wcs &wcs);
// True when the matrix's determinant is positive, which is a mirrored
// frame as described above.
bool wcs_mirrored(const Linear_wcs &wcs);

// Polynomials in 2 variables, as the distortion and the fit use them. The
// coefficient of u^p v^q sits at poly_index(p, q); terms are in order of
// total degree, and within a degree by rising power of v.
constexpr int k_sip_max_order = 5;
constexpr int k_sip_max_inverse = 6;

// How many terms a polynomial of that order has.
constexpr int
poly_terms(int order)
{
    return (order + 1) * (order + 2) / 2;
}

// Where the coefficient of u^p v^q sits.
constexpr int
poly_index(int p, int q)
{
    return (p + q) * (p + q + 1) / 2 + q;
}

// Every monomial u^p v^q of total degree up to `order`, into `out`, which
// must hold poly_terms(order) values.
void poly_basis(int order, double u, double v, double *out);

// A plate solution with distortion, in the SIP convention: with u and v a
// pixel's offsets from the reference pixel,
//     U = u + sum of a[p, q] u^p v^q    (2 <= p + q <= order)
//     V = v + sum of b[p, q] u^p v^q
// and the linear solution is applied to (U, V). `order` 0 means none.
// The reverse polynomials give (u, v) from (U, V) nearly:
//     u = U + sum of ap[p, q] U^p V^q   (p + q <= inverse_order)
// They are written for other software; sky_to_pixel here does not stop at
// them.
struct Sky_wcs {
    Linear_wcs linear;
    int order = 0;
    std::array<double, 21> a{};
    std::array<double, 21> b{};
    int inverse_order = 0;
    std::array<double, 28> ap{};
    std::array<double, 28> bp{};
};

// (u, v) to (U, V): the pixel offsets as the linear solution wants them.
void sip_forward(const Sky_wcs &wcs, double u, double v, double &big_u,
    double &big_v);

// (U, V) back to (u, v), to a millionth of a pixel. False if the
// distortion is too strong to invert there.
bool sip_reverse(const Sky_wcs &wcs, double big_u, double big_v, double &u,
    double &v);

// The place on the sky, in degrees, of frame pixel (x, y), with the
// distortion applied.
void pixel_to_sky(const Sky_wcs &wcs, double x, double y, double &ra_deg,
    double &dec_deg);

// The frame pixel that images a place on the sky, the distortion inverted
// by iteration. False when the place has no image, the matrix cannot be
// inverted, or the distortion cannot be inverted there.
bool sky_to_pixel(const Sky_wcs &wcs, double ra_deg, double dec_deg,
    double &x, double &y);

// Fits the reverse polynomials over a frame of this size, at 2 orders more
// than the distortion's (6 at most). Returns the largest error they leave
// anywhere on a grid finer than the one fitted, in pixels; 0 with no
// distortion.
double fit_sip_reverse(Sky_wcs &wcs, int width, int height);

// The farthest the distortion moves any pixel of the frame, in pixels.
double sip_largest_shift(const Sky_wcs &wcs, int width, int height);

}  // namespace objectica
