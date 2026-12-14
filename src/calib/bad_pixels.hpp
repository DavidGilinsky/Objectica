// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/bad_pixels.hpp
// Purpose:       Finding the pixels that cannot be trusted (hot in the master
//                dark, or of abnormal response in the master flat) and
//                repairing them in a calibrated frame (requirement R-106).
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

// Why a pixel is marked. A pixel may carry more than one.
constexpr std::uint8_t k_bad_hot = 1;            // hot in the master dark
constexpr std::uint8_t k_bad_low_response = 2;   // dim in the master flat
constexpr std::uint8_t k_bad_high_response = 4;  // bright in the master flat
constexpr std::uint8_t k_bad_unrepaired = 8;     // marked, but too few good
                                                 // neighbors to repair from

struct Bad_pixel_options {
    // A pixel is hot when the master dark there exceeds the median of the
    // 64 x 64 tile around it by more than this many camera units. A hot
    // pixel's dark current is subtracted on average, but its extra noise is
    // not, and the brightest ones are not linear at all.
    double hot_adu = 100.0;
    // It must also stand this many robust standard deviations above the
    // tile, so that a noisy master does not mark ordinary pixels.
    double hot_sigma = 10.0;
    // A pixel responds abnormally when the master flat there, divided by
    // the median of the pixels of its own color in the tile around it, is
    // below `flat_low` or above `flat_high`.
    double flat_low = 0.7;
    double flat_high = 1.3;
    // True when the frames come from a color-mosaic sensor: the flat is
    // then compared, and repairs are made, among pixels of the same mosaic
    // position, which lie 2 apart.
    bool cfa = true;
    unsigned threads = 0;    // 0 means all
};

struct Bad_pixel_map {
    long width = 0;
    long height = 0;
    std::vector<std::uint8_t> flags;    // one per pixel, 0 for a good one
    long hot = 0;
    long low_response = 0;
    long high_response = 0;

    // Number of pixels carrying any flag.
    long
    total() const
    {
        long n = 0;
        for (std::uint8_t f : flags) {
            n += f != 0;
        }
        return n;
    }
};

// Builds the map from whichever masters are given; either may be null. The
// dark's pixels are multiplied by `dark_adu_scale` to reach camera units.
// The masters must be the same size. Throws std::runtime_error otherwise,
// or if both are null.
Bad_pixel_map find_bad_pixels(const Image *dark, double dark_adu_scale,
    const Image *flat, const Bad_pixel_options &options);

struct Repair_result {
    long repaired = 0;
    long unrepaired = 0;
};

// Replaces each marked pixel of `image` by the median of the good pixels
// nearest it: the 8 neighbors of its own kind (2 apart on a mosaic sensor,
// adjacent otherwise), widened once to the next ring if fewer than 3 of
// those are good. A pixel with fewer than 3 good neighbors even then is
// left as it was and gains k_bad_unrepaired in the map. Only marked pixels
// change. Throws std::runtime_error if the sizes differ.
//
// A repaired pixel is an estimate, not a measurement. The map says which
// ones they are, so a later stage can leave them out of a fit.
Repair_result repair_bad_pixels(Image &image, Bad_pixel_map &map,
    const Bad_pixel_options &options);

}  // namespace objectica
