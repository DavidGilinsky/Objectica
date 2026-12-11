// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          match.hpp
// Purpose:       Finds the scale, rotation and shift that lay one list of
//                points on another, by comparing the triangles they form.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <vector>

namespace objectica {

struct Match_point {
    double x = 0.0;
    double y = 0.0;
};

// Lays the first list on the second: a point (x, y) of the first goes to
//     scale * R(rotation) * (x, flipped ? -y : y) + (tx, ty)
// where R turns counterclockwise.
struct Similarity {
    double scale = 1.0;
    double rotation_deg = 0.0;
    bool flipped = false;
    double tx = 0.0;
    double ty = 0.0;
    int votes = 0;      // triangle pairs that agree on it
};

struct Match_options {
    // The scale must lie in this range, in units of the second list per
    // unit of the first. It prunes most false triangle pairs.
    double scale_low = 0.0;
    double scale_high = 0.0;
    // How closely the side ratios of 2 triangles must agree.
    double ratio_tolerance = 0.005;
    // Triangles whose longest side is outside this range, in units of the
    // second list, are not formed.
    double min_side = 0.0;
    double max_side = 0.0;
    // Whether the lists are mirror images, when known beforehand.
    std::optional<bool> flipped;
    // How many of the best transformations to return.
    int candidates = 3;
};

struct Match_result {
    std::vector<Similarity> candidates;     // most votes first
    long triangles_first = 0;
    long triangles_second = 0;
    long pairs = 0;                         // triangle pairs that agreed
};

// The shape of a triangle (the ratios of its sides) does not change with
// scale, rotation or shift, so a triangle of the first list and one of the
// second that have the same shape may be the same 3 stars. Each such pair
// gives the transformation that lays one on the other; true pairs all give
// nearly the same one and false pairs scatter, so the transformations that
// collect the most pairs are returned. The points of the first list should
// be given about the middle of their field, since the shift is compared
// there. A list of fewer than 3 points gives no candidates.
Match_result match_triangles(const std::vector<Match_point> &first,
    const std::vector<Match_point> &second, const Match_options &options);

}  // namespace objectica
