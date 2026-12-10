// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/calibrate.hpp
// Purpose:       Calibrating a light frame: subtracting the master dark (or
//                bias) and dividing by the normalized master flat
//                (requirement R-106).
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <array>
#include <thread>
#include <vector>

#include "fits_file.hpp"

namespace objectica {

// A master frame and the factor that turns its pixels into camera units.
struct Master {
    const Image *image = nullptr;
    double adu_scale = 1.0;
};

struct Calibration_options {
    // Which positions of the 2 x 2 mosaic cell share a color, as a group
    // number per position (see cfa_groups). The flat is normalized by the
    // mean of each group separately, so the color of the flat's light source
    // does not rescale red against green, while the 2 green positions are
    // brought to one common response. All zeros, the default, normalizes the
    // flat as a whole, which is right for a monochrome sensor.
    std::array<int, 4> flat_group = {0, 0, 0, 0};
    // A flat pixel below this fraction of its plane's mean is not trusted:
    // the light pixel there is left undivided and counted.
    double flat_floor = 0.05;
    unsigned threads = 0;    // 0 means all
};

struct Calibration_result {
    Image image;    // camera units, sky level preserved
    // The mean the flat was normalized by at each cell position, in the
    // flat's own units. Positions in one group hold the same value.
    std::array<double, 4> flat_means = {0.0, 0.0, 0.0, 0.0};
    long flat_floor_pixels = 0;    // pixels left undivided
    long negative_pixels = 0;      // pixels below 0 after subtraction
};

// Group numbers for a mosaic layout given as 4 color letters in storage
// order ("RGGB"): positions with the same letter get the same number.
std::array<int, 4> cfa_groups(const char cell[4]);

// result = (light - D) / (flat / mean of flat), pixel by pixel, where D is
// the master dark when one is given and otherwise the master bias. A master
// dark as WBPP builds it still contains the bias level, so when both are
// given the bias is not subtracted a second time. Any master may be absent.
// The light is taken to be in camera units already.
//
// Nothing is clipped: a pixel that goes negative stays negative, because
// clipping would bias the sky noise that later measurement relies on.
// Throws std::runtime_error if a master's size differs from the light's.
Calibration_result calibrate(const Image &light, const Master &bias,
    const Master &dark, const Master &flat,
    const Calibration_options &options);

}  // namespace objectica
