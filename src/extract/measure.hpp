// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/measure.hpp
// Purpose:       Measuring every source of a frame: a fit with the frame's
//                star shape held, leaving position and flux free; for
//                brighter sources a check with the shape free and, where
//                that is stretched, a trailed fit; and an aperture sum as a
//                cross-check (design, sections 4.5 and 4.6). Also the
//                source list as a FITS table.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "find.hpp"
#include "fit.hpp"
#include "fits_file.hpp"
#include "psf_field.hpp"

namespace objectica {

// Flags of a measured source. The first 4 are source finding's (find.hpp).
constexpr std::uint16_t k_src_trailed = 16;         // the trailed model fits
                                                    // clearly better
constexpr std::uint16_t k_src_not_measured = 32;    // the fit failed; the
                                                    // position is as found
constexpr std::uint16_t k_src_shape_differs = 64;   // its own shape is not
                                                    // the frame's: blended,
                                                    // or not a star
constexpr std::uint16_t k_src_aperture_partial = 128;  // bad or saturated
                                                    // pixels, or the frame's
                                                    // edge, in the aperture

struct Source {
    // Frame pixels; (0, 0) is the center of the first stored pixel. For a
    // trailed source this is the middle of the trail.
    double x = 0.0;
    double y = 0.0;
    double sigma_x = 0.0;
    double sigma_y = 0.0;
    double rho = 0.0;                // correlation between x and y
    double flux = 0.0;               // fitted, camera units, as a measured
                                     // pixel sees it
    double sigma_flux = 0.0;
    double aperture_flux = 0.0;      // the cross-check sum
    double sigma_aperture = 0.0;
    double aperture_radius = 0.0;    // pixels
    double peak_snr = 0.0;           // from source finding
    // Shape: the source's own where it was fitted free, else the frame's
    // at that place.
    double fwhm = 0.0;
    double elongation = 1.0;
    double angle_deg = 0.0;
    double trail_length = 0.0;       // 0 unless trailed
    double trail_angle_deg = 0.0;
    double chi2 = 0.0;               // per degree of freedom
    int pixels = 0;                  // used by the fit
    std::uint16_t flags = 0;
};

struct Measure_options {
    // Sources standing this far above the noise are also fitted with their
    // shape free.
    double shape_check_snr = 30.0;
    // A source's own width or elongation may differ from the frame's by
    // this fraction before it is flagged.
    double shape_tolerance = 0.25;
    // A source whose own elongation is this many times the frame's is
    // tried with the trailed model, which is kept when it lowers chi2 by
    // at least `trail_gain` and its length is at least half a star width.
    double trail_elongation = 1.5;
    double trail_gain = 25.0;
    // A streak longer than this many star widths is not tried: it is a
    // satellite or an aircraft, and fitting it would take long for
    // nothing. It keeps the shape-differs flag.
    double max_trail_widths = 40.0;
    // The aperture's radius, and the ring the local sky is taken from, in
    // units of the frame's star width at the source.
    double aperture_widths = 2.0;
    double ring_inner_widths = 4.0;
    double ring_outer_widths = 6.0;
    unsigned threads = 0;    // 0 means all
};

struct Measure_result {
    std::vector<Source> sources;    // in the order given
    int measured = 0;
    int not_measured = 0;
    int shape_checked = 0;
    int shape_differs = 0;
    int trailed = 0;
    int failures[6] = {0, 0, 0, 0, 0, 0};    // by Fit_failure
};

// Measures every source found: a fit with the frame's star shape held at
// that place, a second fit with the shape free for bright ones, the
// trailed model for stretched ones, and an aperture sum. A source whose
// fit fails is kept, flagged, at the position found. Throws
// std::runtime_error when `psf` does not belong to the frame.
Measure_result measure_sources(const Frame_view &frame,
    const std::vector<Candidate> &found, const Psf_field &psf,
    const Measure_options &options);

// The source list as a table named SOURCES, and back. Column names are
// those of the design, section 4.6.
Fits_table sources_to_table(const std::vector<Source> &sources);
// Throws std::runtime_error when a column is missing or the columns
// differ in length.
std::vector<Source> sources_from_table(const Fits_table &table);

}  // namespace objectica
