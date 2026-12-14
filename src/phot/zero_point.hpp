// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          zero_point.hpp
// Purpose:       The brightness scale of a frame: the zero point and color
//                term that turn a measured flux into a catalog magnitude,
//                fitted from the reference stars the plate solution
//                matched, and the frame's limiting magnitude.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

#include "fits_file.hpp"
#include "measure.hpp"
#include "reference_catalog.hpp"
#include "solve.hpp"

namespace objectica {

struct Zero_point_options {
    // The color at which the zero point is stated: Gaia BP - RP near the
    // Sun's, since an asteroid shines by reflected sunlight. An assumption
    // (general knowledge, not a source saved for this project); it is
    // recorded with every result.
    double color_pivot = 0.82;
    // A star is set aside when it lies this many times its expected error
    // from the fit: its flux uncertainty and the scatter the fit leaves
    // unexplained, added in quadrature.
    double clip = 3.0;
    // The unexplained scatter is never taken as less than this, magnitudes.
    double floor_mag = 0.005;
    int min_stars = 10;
    // A star takes part only if its flux is this many times its
    // uncertainty. Near the limit of detection the stars found are the
    // ones noise made brighter, and they would pull the scale with them.
    double min_snr = 10.0;
    // The color term is fitted only with this many stars spanning this
    // much color between their 5th and 95th percentiles; otherwise it is
    // taken as 0 and the result says so.
    int min_stars_color = 20;
    double min_color_span = 0.4;
    int max_rounds = 30;
    // The limiting magnitude is that of a star whose fitted flux is this
    // many times its uncertainty.
    double limit_snr = 5.0;
};

// What became of 1 matched star.
struct Star_magnitude {
    int source = 0;             // index into the sources given
    int star = 0;               // index into the stars given
    double color = 0.0;         // BP - RP
    // Catalog magnitude less the magnitude the fit gives the source.
    double d_mag = 0.0;
    double sigma_mag = 0.0;     // from the flux uncertainty alone
    bool used = false;
};

struct Zero_point {
    bool fitted = false;
    std::string reason;         // when not fitted, why
    std::string band;           // the catalog band the scale is in
    // catalog magnitude = zero_point - 2.5 log10(flux)
    //                     + color_term * (color - color_pivot)
    double zero_point = 0.0;
    double sigma_zero_point = 0.0;
    double color_term = 0.0;
    double sigma_color_term = 0.0;
    bool color_fitted = false;
    std::string color_reason;   // when the color term was not fitted, why
    double color_pivot = 0.0;
    int stars_candidate = 0;    // clean matched stars with colors, bright
                                // enough to take part
    int stars_used = 0;
    double rms_mag = 0.0;       // of the stars used
    // The scatter beyond the stars' own flux uncertainties.
    double unexplained_mag = 0.0;
    double faintest_used = 0.0; // catalog magnitudes of the stars used
    double brightest_used = 0.0;
    double color_low = 0.0;     // 5th and 95th percentiles of their colors
    double color_high = 0.0;
    int rounds = 0;
    // The magnitude, at the pivot color, of a star whose fitted flux is
    // `limit_snr` times the flux uncertainty of the frame's faint
    // sources; not-a-number when the frame has none to judge by.
    double limiting_mag = 0.0;
    double limit_snr = 0.0;
    double faint_sigma_flux = 0.0;  // that uncertainty, camera units
    std::vector<Star_magnitude> stars;
};

// `matched` is the plate solution's list of sources on catalog stars.
// Never throws for a frame that cannot be calibrated: the result says why.
Zero_point fit_zero_point(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars,
    const std::vector<Star_residual> &matched,
    const Zero_point_options &options);

struct Magnitude {
    double mag = 0.0;           // not-a-number for a flux not above 0
    // From the flux uncertainty and the zero point's own. The scatter
    // among the reference stars and the color assumed are not in it.
    double sigma = 0.0;
};

// The magnitude of a source of this flux and color on the frame's scale.
Magnitude magnitude_of(const Zero_point &zero, double flux,
    double sigma_flux, double color);

// The brightness scale as FITS header cards, and the test for a keyword
// that belongs to one.
std::vector<Card> zero_point_cards(const Zero_point &zero);
// True for a keyword zero_point_cards writes.
bool is_zero_point_key(const std::string &key);

}  // namespace objectica
