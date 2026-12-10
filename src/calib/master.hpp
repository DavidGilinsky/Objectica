// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/master.hpp
// Purpose:       Building a master dark, flat or bias frame from raw
//                calibration frames, so that calibration needs no other
//                program (requirement R-111).
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <array>
#include <string>
#include <vector>

#include "dialect.hpp"
#include "fits_file.hpp"

namespace objectica {

// Combines one pixel's values across frames. The values are reordered.
//   1 value   that value
//   2 values  their mean
//   3 values  their median
//   4 or more the mean of those within `sigma` robust standard deviations
//             of the median, where the robust standard deviation is 1.4826
//             times the median absolute deviation, and is never taken to be
//             less than a thousandth of the median's size, so that frames
//             that happen to agree exactly do not reject their neighbors.
// `rejected` is increased by the number of values left out.
float combine_pixel(float *values, int count, double sigma, long &rejected);

struct Master_options {
    double reject_sigma = 3.0;
    unsigned threads = 0;    // 0 means all

    // For flats only. A frame subtracted from every flat before anything
    // else: a master dark of the flats' exposure, or a master bias. Null
    // subtracts nothing.
    const Image *subtract = nullptr;
    double subtract_adu_scale = 1.0;
    // For flats only: scale every flat to a mean of 1 before combining, so
    // that flats taken at different brightness carry equal weight. The mean
    // is taken per group of mosaic positions (see cfa_groups); all zeros
    // treats the frame as a whole.
    bool normalize = false;
    std::array<int, 4> flat_group = {0, 0, 0, 0};

    // Upper limit on the memory used to hold rows from all frames at once.
    std::size_t buffer_bytes = std::size_t(1) << 30;
};

struct Master_result {
    Image image;
    int frames = 0;
    long rejected_values = 0;     // across all pixels and frames
    // For a normalized flat: the mean each frame was divided by, per mosaic
    // position, in input order. Empty otherwise.
    std::vector<std::array<double, 4>> frame_means;
};

// Combines the frames pixel by pixel with combine_pixel. All sources must
// have the same size. Rows are read a strip at a time, so memory use is set
// by options.buffer_bytes and not by the number of frames. When
// `read_in_parallel` is true the sources are read from several threads at
// once, which each source must allow.
// Throws std::runtime_error for no sources, differing sizes, a subtract
// frame of the wrong size, or a flat whose mean is not positive.
Master_result build_master(const std::vector<Row_source *> &sources,
    const Master_options &options, bool read_in_parallel);

// Whether a set of frames belongs in one master. `errors` are reasons not to
// combine them at all; `warnings` are things to look at.
struct Input_check {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    double mean_temp_c = 0.0;
    bool has_temp = false;
};

// All frames must be of `type` (Dark, Flat or Bias) and agree in size,
// binning, gain, offset, instrument and, for darks, exposure. Sensor
// temperatures more than 1 degree apart, flats of differing filters and a
// count under 10 are warnings.
Input_check check_master_inputs(const std::vector<Frame_meta> &metas,
    const std::vector<std::pair<long, long>> &sizes, Frame_type type);

}  // namespace objectica
