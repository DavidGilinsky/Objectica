// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/bayer.hpp
// Purpose:       The color filter layout of a one-shot color sensor, and
//                extraction of its 4 color planes without interpolation
//                (requirement R-102).
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <optional>
#include <string>

#include "fits_file.hpp"

namespace objectica {

// Which color sits at each position of the repeating 2 x 2 cell, in storage
// order: cell[0] is (x even, y even), cell[1] is (x odd, y even), cell[2] is
// (x even, y odd), cell[3] is (x odd, y odd), where y counts stored rows.
struct Cfa_layout {
    char cell[4];
};

// Builds the layout from the header's values.
//   pattern    BAYERPAT, 4 letters from R, G, B, for example "RGGB"
//   x_offset   XBAYROFF; an odd value shifts the pattern by 1 column
//   y_offset   YBAYROFF; an odd value shifts it by 1 row
//   bottom_up  true when ROWORDER says the first stored row is the bottom of
//              the picture. BAYERPAT describes the picture from its top, so
//              with an even number of rows the stored pattern is the given
//              one with its 2 rows exchanged. No frame in the archive this
//              was developed against is bottom-up, so that branch is tested
//              on synthetic data only.
//   height     number of image rows
// Returns nothing if the pattern is not 4 letters from R, G and B.
std::optional<Cfa_layout> make_cfa_layout(const std::string &pattern,
    int x_offset, int y_offset, bool bottom_up, long height);

// The 4 positions as a string in storage order, for display.
std::string cfa_text(const Cfa_layout &layout);

// One color plane: the pixels at position `index` (0 to 3) of every cell, as
// an image of half the width and half the height. No pixel is interpolated,
// so star centers are not moved. An odd final row or column is dropped.
Image extract_plane(const Image &mosaic, int index);

// The 2 cell positions that hold green, in ascending order. Nothing if the
// layout does not have exactly 2.
std::optional<std::pair<int, int>> green_positions(const Cfa_layout &layout);

}  // namespace objectica
