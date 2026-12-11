// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/find.hpp
// Purpose:       Finding the sources in a detection image: everything that
//                stands above the noise after smoothing, with neighbors
//                that run together told apart (design, section 4.3). The
//                positions found here are starting points for the fits,
//                not measurements.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <vector>

#include "background.hpp"
#include "detection.hpp"

namespace objectica {

constexpr std::uint8_t k_src_edge = 1;         // touches the frame's edge
constexpr std::uint8_t k_src_saturated = 2;    // contains saturated pixels
constexpr std::uint8_t k_src_bad = 4;          // contains repaired pixels
constexpr std::uint8_t k_src_blended = 8;      // a neighbor's light reaches it

struct Find_options {
    // Expected star width (full width at half maximum) in frame pixels. The
    // detection image is smoothed with a Gaussian of this width, which is
    // the filter that best brings out a star of that width in noise.
    double fwhm = 5.5;
    // A source's smoothed peak must stand this many times above the noise
    // of the smoothed image.
    double threshold = 4.0;
    // Pixels down to this level around a peak belong to the source.
    double grow_threshold = 2.0;
    // 2 peaks joined above the grow threshold are separate sources only
    // when the lower one stands above the dip between them by this many
    // times the noise, and by this share of its own height. Otherwise it is
    // a bump on the other and is absorbed.
    double dip_sigma = 3.0;
    double dip_fraction = 0.10;
    // 2 separate sources are marked as blended when the dip between them
    // is at least this share of the lower peak, so each one's light reaches
    // the other. Bright stars whose faint outskirts merely meet are not.
    double blend_fraction = 0.02;
    // A source of fewer detection pixels than this is dropped: a single
    // pixel above the grow threshold is a cosmic ray or a noise spike.
    int min_pixels = 3;
    unsigned threads = 0;    // 0 means all
};

// One source as found. Positions and boxes are in frame pixels, with
// integer values at pixel centers, whatever the detection image's scale.
struct Candidate {
    double x = 0.0;         // the smoothed peak, refined between pixels
    double y = 0.0;
    float snr = 0.0f;       // smoothed peak over smoothed noise
    float peak = 0.0f;      // smoothed peak above the sky, camera units
    float flux = 0.0f;      // light above the sky within the source's
                            // pixels, as if every frame pixel saw what a
                            // measured one does: a rough figure
    long pixels = 0;        // detection pixels belonging to the source
    long x_min = 0;
    long x_max = 0;
    long y_min = 0;
    long y_max = 0;
    std::uint8_t flags = 0;
};

struct Find_result {
    std::vector<Candidate> sources;    // brightest first
    long pixels_above_grow = 0;        // detection pixels above the grow
                                       // threshold
    long dropped_faint = 0;            // islands whose peak was below the
                                       // threshold
    long dropped_small = 0;            // islands of too few pixels
    long absorbed = 0;                 // bumps absorbed into a neighbor
};

// Throws std::runtime_error when the background does not belong to the
// detection image.
Find_result find_sources(const Detection_image &detection,
    const Background &background, const Find_options &options);

}  // namespace objectica
