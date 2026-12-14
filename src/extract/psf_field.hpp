// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/psf_field.hpp
// Purpose:       The frame's star profile: bright, clean stars are fitted
//                with their shape free, and from those fits the shape is
//                described as a smooth function of position, since a wide
//                field's corners do not look like its center (design,
//                section 4.4).
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <vector>

#include "find.hpp"
#include "fit.hpp"
#include "profile.hpp"

namespace objectica {

struct Psf_options {
    Profile_family family = Profile_family::Moffat;
    // Stars used must stand this far above the noise and carry none of the
    // edge, saturated or blended flags.
    double min_snr = 50.0;
    // The frame is divided into this many cells and the brightest few
    // eligible stars of each are fitted, so the whole field is covered and
    // no rich corner outvotes the rest.
    int cells_x = 8;
    int cells_y = 6;
    int per_cell = 12;
    // Degree of the polynomials in position: 0 is one shape for the whole
    // frame, 2 the default. It is lowered when there are too few stars to
    // support it.
    int order = 2;
    // A first guess of the star width, frame pixels. It need not be close:
    // if the stars are found to differ from it by more than 20%, the fits
    // are run again from the width found.
    double fwhm_guess = 5.5;
    double beta_guess = 3.0;
    unsigned threads = 0;       // 0 means all
};

// One star that was tried.
struct Psf_star {
    double x = 0.0;         // as found
    double y = 0.0;
    float snr = 0.0f;
    float found_flux = 0.0f;    // source finding's rough figure
    Fit_result fit;         // shape free; for a Moffat, the exponent held
                            // at the frame's value
    bool used = false;      // fitted, and kept by the smooth description
};

struct Psf_field {
    Profile_family family = Profile_family::Moffat;
    double beta = 3.0;      // one Moffat exponent for the frame
    int order = 0;
    long width = 0;         // of the frame
    long height = 0;
    // Coefficients of 3 polynomials in position, for the elements of the
    // inverse of the shape's matrix [[a, b], [b, c]]. Those elements vary
    // smoothly even where a star is round and its orientation undefined.
    std::vector<double> wxx;
    std::vector<double> wxy;
    std::vector<double> wyy;

    double fwhm_start = 0.0;    // the width the fits finally started from
    int eligible = 0;       // stars passing the flags and brightness
    int tried = 0;          // after the pick per cell
    int fitted = 0;         // whose fits succeeded
    int used = 0;           // kept by the smooth description
    double median_fwhm = 0.0;
    double median_elongation = 1.0;
    double median_reduced_chi2 = 0.0;
    // Scatter of the stars' own widths about the description, in pixels:
    // how well a smooth function describes this frame.
    double fwhm_scatter = 0.0;
    std::vector<Psf_star> stars;

    // The share of the frame, sampled on a 9 by 9 grid, where the
    // polynomials do not describe a shape at all (their matrix is not
    // positive definite). Stars only a pixel or 2 wide can leave the
    // description that poorly held. 0 for a description that holds
    // everywhere.
    double unusable_share = 0.0;

    // The frame's star shape at a place. Where the polynomials give no
    // shape, the answer is a round star of the frame's median width, so a
    // caller always has a shape to fit with.
    Shape shape_at(double x, double y) const;
    // True when the polynomials themselves give a shape there.
    bool described_at(double x, double y) const;
};

// Throws std::runtime_error when fewer than 10 stars can be fitted.
Psf_field measure_psf(const Frame_view &frame,
    const std::vector<Candidate> &sources, const Psf_options &options);

}  // namespace objectica
