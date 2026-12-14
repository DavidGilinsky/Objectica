// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/background.hpp
// Purpose:       The sky level and the noise at every point of an image,
//                estimated on a mesh of cells with sources set aside
//                (design, section 4.1). Every later uncertainty rests on
//                the noise found here.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <vector>

#include "fits_file.hpp"

namespace objectica {

struct Background_options {
    // Side of a mesh cell, in pixels of the image given. It must be large
    // against a star and small against the changes in the sky.
    int cell = 64;
    // Values further than this many robust standard deviations from a
    // cell's median are set aside, and the median is taken again, until
    // nothing more is set aside.
    double clip_sigma = 3.0;
    int clip_rounds = 20;
    // A cell with a smaller share of usable pixels than this has no
    // estimate of its own and takes its neighbors'.
    double min_usable = 0.25;
    unsigned threads = 0;    // 0 means all
};

struct Background {
    long width = 0;
    long height = 0;
    long nx = 0;                // cells across
    long ny = 0;                // cells down
    std::vector<double> xs;     // cell centers, in pixels
    std::vector<double> ys;
    // Each cell's value is replaced by the median of itself and its pairs
    // of opposite neighbors. A corner cell has no such pair and keeps its
    // own value, so an object filling a corner cell is not smoothed away.
    std::vector<float> sky;     // nx * ny, after smoothing
    std::vector<float> noise;   // nx * ny, after smoothing
    long cells_filled = 0;      // cells that took their neighbors' values
    float median_sky = 0.0f;    // over the mesh
    float median_noise = 0.0f;

    // Values between cell centers are interpolated linearly in each axis.
    // Outside the outermost centers, in the half cell at each edge, the
    // sky continues the slope of the nearest 2 cells; the noise holds the
    // nearest cell's value.
    float sky_at(double x, double y) const;
    // The noise at pixel (x, y), interpolated as described above and held
    // at the nearest cell's value beyond the outermost centers.
    float noise_at(double x, double y) const;
};

// `flags` has one entry per pixel, 0 for a pixel to use, or is null. Throws
// std::runtime_error when the image is smaller than one cell or no cell has
// enough usable pixels.
Background estimate_background(const Image &image,
    const std::vector<std::uint8_t> *flags,
    const Background_options &options);

// The sky at every pixel, for subtracting or for looking at.
Image render_sky(const Background &background, unsigned threads = 0);

}  // namespace objectica
