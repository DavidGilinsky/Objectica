// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/fit.hpp
// Purpose:       Fitting a star profile to the pixels of one source, where
//                they sit on the frame, by weighted least squares (design,
//                sections 3, 4.2 and 4.5). Gives the position, the flux,
//                optionally the shape, and their uncertainties.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <limits>
#include <vector>

#include "background.hpp"
#include "bayer.hpp"
#include "detection.hpp"
#include "fits_file.hpp"
#include "profile.hpp"

namespace objectica {

// What a fit needs to know of the frame. Nothing is copied; everything
// pointed to must outlive the view.
struct Frame_view {
    const Image *image = nullptr;
    // The color mosaic, or null when every pixel is measured. On a mosaic
    // only the green pixels are, each at its own place: none is
    // interpolated.
    const Cfa_layout *layout = nullptr;
    // The bad pixel map's flags, one per frame pixel, or null. A pixel on
    // it was repaired, so it is an estimate and is left out.
    const std::vector<std::uint8_t> *bad = nullptr;
    // A pixel at or above this is left out.
    float saturation = std::numeric_limits<float>::infinity();
    // Sky and noise, as estimated on the detection image.
    const Background *background = nullptr;
    int step = 1;        // frame pixels per detection pixel
    int averaged = 1;    // frame pixels averaged into a detection pixel
    // Electrons per camera unit. 0 when unknown: the noise of the star's
    // own light is then left out, and bright stars' uncertainties come out
    // too small.
    double electrons_per_adu = 0.0;

    // True for a pixel inside the image that, on a mosaic, is green. Bad
    // and saturated pixels are not tested here.
    bool measured(long x, long y) const;    // a pixel fits may use
    // The sky at a frame position, camera units, from the background mesh.
    double sky(double x, double y) const;   // at a frame position
    // The noise of 1 frame pixel at a frame position: the detection
    // image's noise times the square root of `averaged`.
    double noise(double x, double y) const; // of 1 frame pixel there
};

// Gathers a view from the frame, its detection image and background.
// `saturation` is in camera units; `layout` and `bad` may be null. Throws
// std::runtime_error when the bad pixel map does not match the frame's
// size or the background does not belong to the detection image.
Frame_view make_frame_view(const Image &image, const Cfa_layout *layout,
    const std::vector<std::uint8_t> *bad, float saturation,
    const Detection_image &detection, const Background &background,
    double electrons_per_adu);

// Which quantities a fit may change.
constexpr unsigned k_free_position = 1;
constexpr unsigned k_free_flux = 2;
constexpr unsigned k_free_background = 4;    // a constant under the star
constexpr unsigned k_free_shape = 8;         // a, b, c
constexpr unsigned k_free_beta = 16;         // Moffat exponent
constexpr unsigned k_free_trail = 32;        // trail length and direction

struct Fit_start {
    double x = 0.0;       // frame pixels, integer values at pixel centers
    double y = 0.0;
    double flux = 0.0;    // total, camera units, as a measured pixel sees
    double background = 0.0;
    Shape shape;
    // A source that moved during the exposure is the star shape drawn out
    // along a straight segment of this length, in pixels, centered on
    // (x, y) and pointing this way from +x toward +y. 0 is a star.
    double trail_length = 0.0;
    double trail_angle_deg = 0.0;
};

struct Fit_options {
    Profile_family family = Profile_family::Moffat;
    unsigned free = k_free_position | k_free_flux;
    // Pixels within this distance of the starting position, or of the
    // starting trail, are fitted. 0 means 3 times the starting shape's
    // major width.
    double radius = 0.0;
    int max_iterations = 60;
    // With fewer usable pixels than this the source is not measured.
    int min_pixels = 12;
};

enum class Fit_failure {
    None,
    TooFewPixels,     // too little left after bad and saturated pixels
    NoDescent,        // no step from the start improved the fit
    NotConverged,     // still changing at the iteration limit
    Singular,         // the pixels do not determine the free quantities
    Wandered          // the position left the fitted region
};

// A few words for a person saying how a fit ended; "fitted" for None.
const char *fit_failure_text(Fit_failure failure);

struct Fit_result {
    Fit_failure failure = Fit_failure::None;
    double x = 0.0;
    double y = 0.0;
    double flux = 0.0;
    double background = 0.0;
    Shape shape;
    // The middle of the trail is (x, y), which is where the source was at
    // mid-exposure. The angle is in [0, 180).
    double trail_length = 0.0;
    double trail_angle_deg = 0.0;
    double sigma_trail_length = 0.0;
    // 1-sigma uncertainties from the curvature of the fit, and the
    // correlation between x and y. 0 for a quantity that was not free.
    double sigma_x = 0.0;
    double sigma_y = 0.0;
    double rho = 0.0;
    double sigma_flux = 0.0;
    double chi2 = 0.0;      // weighted sum of squared residuals
    int dof = 0;            // pixels used less free quantities
    int pixels = 0;         // used
    int excluded = 0;       // measured pixels in reach that were bad or
                            // saturated
    int iterations = 0;

    // True when the fit succeeded.
    bool
    ok() const
    {
        return failure == Fit_failure::None;
    }

    // Near 1 when the model and the noise are both right.
    double
    reduced_chi2() const
    {
        return dof > 0 ? chi2 / dof : 0.0;
    }
};

// Weighted least squares fit of the profile model (a star, or a trail when
// the start has a length) to the measured pixels around `start`, changing
// only the quantities `options.free` names. A fit that cannot be made is
// reported in the result's `failure`, with the last values reached. Throws
// std::runtime_error when the starting shape is not valid, the trail
// length is negative, or a pixel's noise is not positive.
Fit_result fit_source(const Frame_view &frame, const Fit_start &start,
    const Fit_options &options);

}  // namespace objectica
