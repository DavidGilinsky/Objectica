// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection.hpp
// Purpose:       The tangent-plane projection between the sky and a flat
//                frame, and the linear plate solution built on it.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

namespace objectica {

// The tangent-plane (gnomonic) projection about a point of the sky: the
// projection FITS calls TAN. `xi` grows to the east and `eta` to the north,
// both in degrees, and both are 0 at the tangent point. Returns false for
// a place 90 degrees or more from the tangent point, which has no image.
bool tan_project(double ra0_deg, double dec0_deg, double ra_deg,
    double dec_deg, double &xi_deg, double &eta_deg);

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
double wcs_rotation_deg(const Linear_wcs &wcs);
bool wcs_mirrored(const Linear_wcs &wcs);

}  // namespace objectica
