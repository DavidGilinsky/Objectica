// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/detection.hpp
// Purpose:       The image sources are found on: for a color-mosaic frame the
//                average of the 2 green pixels of each 2 x 2 cell, for a
//                monochrome frame the frame itself (design, section 3).
//                Sources are found here and measured elsewhere.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <vector>

#include "bayer.hpp"
#include "fits_file.hpp"

namespace objectica {

constexpr std::uint8_t k_det_bad = 1;          // a contributing pixel is on
                                               // the bad pixel map
constexpr std::uint8_t k_det_saturated = 2;    // a contributing pixel is at
                                               // or above the saturation level

struct Detection_image {
    Image image;
    // One per detection pixel, 0 for a pixel that can be trusted.
    std::vector<std::uint8_t> flags;
    // Frame pixels per detection pixel along each axis: 2 for a mosaic, 1
    // for a monochrome frame.
    int step = 1;
    // Frame pixels averaged into each detection pixel. The noise of a
    // single frame pixel is the detection image's noise times the square
    // root of this.
    int averaged = 1;
    long saturated = 0;    // detection pixels flagged saturated
    long bad = 0;          // detection pixels flagged bad

    // Where the center of detection pixel (x, y) lies on the frame, in
    // frame pixels with integer values at pixel centers. The 2 green pixels
    // of a cell sit on a diagonal, so their mean position is the cell's
    // center.
    double
    frame_x(double x) const
    {
        return step * x + 0.5 * (step - 1);
    }

    // The same for the y axis.
    double
    frame_y(double y) const
    {
        return step * y + 0.5 * (step - 1);
    }
};

// `layout` is null for a monochrome frame. `bad_flags` is the bad pixel
// map's flags, one per frame pixel, or null. A frame pixel at or above
// `saturation` (camera units) is saturated. A mosaic frame of odd width or
// height loses its last column or row. Throws std::runtime_error when the
// layout does not have exactly 2 green positions.
Detection_image make_detection_image(const Image &frame,
    const Cfa_layout *layout, const std::vector<std::uint8_t> *bad_flags,
    float saturation, unsigned threads = 0);

}  // namespace objectica
