// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/bayer.cpp
// Purpose:       Implementation of the color filter layout and plane
//                extraction.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "bayer.hpp"

#include <cctype>
#include <utility>

namespace objectica {

std::optional<Cfa_layout>
make_cfa_layout(const std::string &pattern, int x_offset, int y_offset,
    bool bottom_up, long height)
{
    if (pattern.size() != 4) {
        return std::nullopt;
    }
    Cfa_layout layout;
    for (int i = 0; i < 4; ++i) {
        const char c = static_cast<char>(
            std::toupper(static_cast<unsigned char>(pattern[i])));
        if (c != 'R' && c != 'G' && c != 'B') {
            return std::nullopt;
        }
        layout.cell[i] = c;
    }
    if (x_offset % 2 != 0) {
        std::swap(layout.cell[0], layout.cell[1]);
        std::swap(layout.cell[2], layout.cell[3]);
    }
    if (y_offset % 2 != 0) {
        std::swap(layout.cell[0], layout.cell[2]);
        std::swap(layout.cell[1], layout.cell[3]);
    }
    if (bottom_up && height % 2 == 0) {
        std::swap(layout.cell[0], layout.cell[2]);
        std::swap(layout.cell[1], layout.cell[3]);
    }
    return layout;
}

std::string
cfa_text(const Cfa_layout &layout)
{
    return std::string(layout.cell, 4);
}

Image
extract_plane(const Image &mosaic, int index)
{
    const long dx = index % 2;
    const long dy = index / 2;
    Image plane;
    plane.width = mosaic.width / 2;
    plane.height = mosaic.height / 2;
    plane.pixels.resize(static_cast<std::size_t>(plane.width * plane.height));
    for (long y = 0; y < plane.height; ++y) {
        const float *src = mosaic.pixels.data() +
            static_cast<std::size_t>((2 * y + dy) * mosaic.width + dx);
        float *dst = plane.pixels.data() +
            static_cast<std::size_t>(y * plane.width);
        for (long x = 0; x < plane.width; ++x) {
            dst[x] = src[2 * x];
        }
    }
    return plane;
}

std::optional<std::pair<int, int>>
green_positions(const Cfa_layout &layout)
{
    int found[4];
    int count = 0;
    for (int i = 0; i < 4; ++i) {
        if (layout.cell[i] == 'G') {
            found[count++] = i;
        }
    }
    if (count != 2) {
        return std::nullopt;
    }
    return std::make_pair(found[0], found[1]);
}

}  // namespace objectica
