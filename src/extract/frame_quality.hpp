// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          frame_quality.hpp
// Purpose:       Whether a frame is fit to measure, judged from its
//                sources: a frame in which the telescope moved during the
//                exposure shows every star twice, the same step apart.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

#include "measure.hpp"

namespace objectica {

struct Quality_options {
    // The brightest sources looked at, and how far apart 2 images of 1
    // star are looked for, in pixels. A partner may be fainter than its
    // star, when the telescope spent less of the exposure there, so
    // partners are sought among this many times as many sources.
    int brightest = 400;
    double reach = 250.0;
    int partner_factor = 5;
    // 2 sources count as the same step apart within this many pixels.
    double tolerance = 2.0;
    // A frame is called doubled when this share of the brightest sources
    // have a partner at the commonest step, and at least this many do.
    double doubled_share = 0.3;
    int doubled_least = 12;
};

struct Frame_quality {
    bool judged = false;        // false with too few sources to tell
    bool doubled = false;
    // The commonest step between 2 sources, pixels, and how many of the
    // sources looked at have a partner that step away.
    double step_x = 0.0;
    double step_y = 0.0;
    int with_partner = 0;
    int looked_at = 0;
    // What to tell a person, empty when nothing is wrong.
    std::string verdict;
};

// Looks for 1 step, in pixels, that separates many pairs of the brightest
// sources, which is the sign of a frame whose stars are doubled. Sources
// that were not measured or have no positive flux are left out. With too
// few sources (under twice `doubled_least`) the result has `judged`
// false.
Frame_quality judge_frame(const std::vector<Source> &sources,
    const Quality_options &options);

}  // namespace objectica
