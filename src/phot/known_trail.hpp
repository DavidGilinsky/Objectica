// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/phot/known_trail.hpp
// Purpose:       Measuring an object whose motion is known as the trail it
//                left: the trail's length and direction on the detector
//                from the orbit, the fit with both held, and the fit's
//                place and uncertainty on the sky.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Why: an object that moves during an exposure is not a star's shape. Fitted
// as one, its position along the motion scatters more than the fit claims.
// Measured on 2 nights of real frames (design-known-objects.md, section 13):
// the ratio of scatter to claimed uncertainty along the motion was 1.80 and
// 3.28 with the star shape and 1.28 and 0.96 with the trail, for trails of
// 0.5 to 3 star widths; across the motion it did not change.
//
// Model: the frame's star shape drawn evenly along a straight segment
// centered on the object's place at mid-exposure (fit.hpp). The segment's
// length is the predicted rate times the exposure, and its direction is
// the predicted position angle, both carried to the detector through the
// plate solution. Only the position and the flux are fitted. At these
// brightnesses the image itself cannot tell a trail from a star (measured:
// chi2 per degree of freedom 1.009 against 1.012), so the trail must come
// from the orbit.
//
// Validity: uniform motion in a straight line over the exposure, and an
// exposure that the header's duration describes (a gap in guiding or a
// shutter that closed early is not modeled). Trails long enough for the
// plate solution's distortion to bend them are not handled; none is near
// that in 10-minute exposures of minor planets.
//
// Units: angles on the sky in degrees, position angles east of north,
// lengths on the sky in arcseconds; detector positions in frame pixels with
// (0, 0) the center of the first stored pixel, directions in degrees from
// +x toward +y.
#pragma once

#include "fit.hpp"
#include "projection.hpp"
#include "psf_field.hpp"

namespace objectica {

struct Trail_on_frame {
    bool ok = false;            // false when an end cannot be projected
    double length_px = 0.0;
    double angle_deg = 0.0;     // in (-180, 180]
};

// The segment a body centered on (ra, dec) and moving toward position
// angle `pa_deg` covers on the detector when it moves `length_arcsec` on
// the sky. Both ends are projected through the solution.
Trail_on_frame trail_on_frame(const Sky_wcs &wcs, double ra_deg,
    double dec_deg, double pa_deg, double length_arcsec);

// The frame's star shape at (x, y), drawn along a segment of that length
// and direction, fitted with position and flux free. `flux` is where the
// fit starts. A length of 0 is the star fit.
Fit_result fit_known_trail(const Frame_view &frame, const Psf_field &psf,
    double x, double y, double flux, double length_px, double angle_deg);

// A fitted detector position on the sky, with the variances that the fit's
// own uncertainty gives there (arcseconds squared; right ascension's with
// the cosine of declination in it). The plate solution's own uncertainty
// is not in them.
struct Fit_on_sky {
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double var_ra = 0.0;
    double var_dec = 0.0;
};

// `sigma_x` and `sigma_y` are in pixels and `rho` is their correlation.
// The sky's motion for a step of 1 pixel is taken by differences across
// the pixel.
Fit_on_sky fit_on_sky(const Sky_wcs &wcs, double x, double y,
    double sigma_x, double sigma_y, double rho);

// A total uncertainty in which 1 fit's part is exchanged for another's.
// The total was formed as the root of (factor^2 x old_var + the rest); the
// answer is the root of (factor^2 x new_var + the rest). The rest is never
// taken as less than 0.
double exchange_fit_part(double total, double factor, double old_var,
    double new_var);

}  // namespace objectica
