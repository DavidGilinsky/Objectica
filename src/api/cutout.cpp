// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/cutout.cpp
// Purpose:       A small picture cut from a frame around a place, and the
//                arithmetic between the frame's pixels and the picture's.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "cutout.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace objectica {

namespace {

// The middle value of `values`, which is reordered; 0 when empty.
double
median_of(std::vector<float> &values)
{
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(),
        values.begin() + static_cast<std::ptrdiff_t>(middle), values.end());
    return values[middle];
}

}  // namespace

// Tries the 8 orientations and keeps the one whose picture x points most
// nearly west and picture y most nearly south.
Orientation
orientation_north_up(double east_x, double north_x, double east_y,
    double north_y)
{
    Orientation best;
    double best_score = -1.0e300;
    for (int swap = 0; swap < 2; ++swap) {
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                Orientation t;
                t.xx = swap == 0 ? sx : 0;
                t.xy = swap == 0 ? 0 : sx;
                t.yx = swap == 0 ? 0 : sy;
                t.yy = swap == 0 ? sy : 0;
                // The frame step that is 1 picture pixel to the right is
                // (xx, xy), and 1 pixel down is (yx, yy): the turn's
                // inverse is its transpose.
                const double east_of_right = east_x * t.xx + east_y * t.xy;
                const double north_of_down = north_x * t.yx + north_y * t.yy;
                const double score = -east_of_right - north_of_down;
                if (score > best_score) {
                    best_score = score;
                    best = t;
                }
            }
        }
    }
    return best;
}

// Frame position to picture position: the offset from the center cell, in
// cells, turned, and measured from the picture's middle pixel.
void
Cutout_geometry::to_picture(double frame_x, double frame_y, double &x,
    double &y) const
{
    // A cell k holds frame pixels k step to k step + step - 1, and its
    // center is at k on this scale.
    const double cx = (frame_x + 0.5) / step - 0.5 -
        static_cast<double>(center_cell_x);
    const double cy = (frame_y + 0.5) / step - 0.5 -
        static_cast<double>(center_cell_y);
    x = size / 2 + turn.xx * cx + turn.xy * cy;
    y = size / 2 + turn.yx * cx + turn.yy * cy;
}

// Picture pixel to frame cell: the turn's inverse, which is its transpose.
void
Cutout_geometry::to_cell(int picture_x, int picture_y, long &cell_x,
    long &cell_y) const
{
    const long px = picture_x - size / 2;
    const long py = picture_y - size / 2;
    cell_x = center_cell_x + turn.xx * px + turn.yx * py;
    cell_y = center_cell_y + turn.xy * px + turn.yy * py;
}

// Inside when within half a pixel of a pixel center.
bool
Cutout_geometry::inside(double x, double y) const
{
    return x >= -0.5 && y >= -0.5 && x < size - 0.5 && y < size - 0.5;
}

// Centers the picture on the cell or pixel that holds the position.
Cutout_geometry
cutout_geometry(double center_x, double center_y, int size, bool mosaic,
    const Orientation &turn)
{
    if (size < 8 || size > 2048) {
        throw std::invalid_argument("a picture is from 8 to 2048 pixels "
            "square");
    }
    Cutout_geometry g;
    g.size = size;
    g.step = mosaic ? 2 : 1;
    g.turn = turn;
    // The cell (or pixel) holding the center: a frame pixel reaches half a
    // pixel either side of its center, and a cell starts on an even one.
    g.center_cell_x = static_cast<long>(
        std::floor((center_x + 0.5) / g.step));
    g.center_cell_y = static_cast<long>(
        std::floor((center_y + 0.5) / g.step));
    return g;
}

// Reads the rows the picture covers, makes each picture pixel, and
// stretches from the picture's own sky and noise.
Cutout
cut_picture(Row_source &frame, const Cfa_layout *layout,
    const Cutout_geometry &geometry, double stretch)
{
    if (!(stretch > 0.0)) {
        throw std::invalid_argument("the stretch must be above 0");
    }
    const int size = geometry.size;
    const int step = geometry.step;
    const long width = frame.width();
    const long height = frame.height();
    Cutout out;
    out.geometry = geometry;
    out.pixels.assign(static_cast<std::size_t>(size) * size, 0);

    // Which of a cell's 4 pixels are shown: its 2 greens, or all 4.
    bool use[4] = {true, true, true, true};
    if (step == 2 && layout != nullptr) {
        const auto greens = green_positions(*layout);
        if (greens) {
            for (int i = 0; i < 4; ++i) {
                use[i] = i == greens->first || i == greens->second;
            }
        }
    }

    // The frame rows the picture covers that exist: whichever way it is
    // turned, its cells lie within size / 2 + 1 of the center cell.
    const long reach = size / 2 + 1;
    const long row_low = std::max<long>(
        (geometry.center_cell_y - reach) * step, 0);
    const long row_high = std::min<long>(
        (geometry.center_cell_y + reach + 1) * step, height);
    std::vector<float> values(static_cast<std::size_t>(size) * size, 0.0f);
    std::vector<char> on_frame(values.size(), 0);
    if (row_high > row_low) {
        std::vector<float> rows(
            static_cast<std::size_t>((row_high - row_low) * width));
        frame.read_rows(row_low, row_high - row_low, rows.data());
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                long cell_x = 0;
                long cell_y = 0;
                geometry.to_cell(i, j, cell_x, cell_y);
                double sum = 0.0;
                int count = 0;
                for (int dy = 0; dy < step; ++dy) {
                    for (int dx = 0; dx < step; ++dx) {
                        const long x = cell_x * step + dx;
                        const long y = cell_y * step + dy;
                        if (x < 0 || x >= width || y < row_low ||
                            y >= row_high) {
                            continue;
                        }
                        if (step == 2 && !use[2 * (y % 2) + (x % 2)]) {
                            continue;
                        }
                        sum += rows[static_cast<std::size_t>(
                            (y - row_low) * width + x)];
                        ++count;
                    }
                }
                if (count == 0) {
                    continue;
                }
                const std::size_t at = static_cast<std::size_t>(j) * size + i;
                values[at] = static_cast<float>(sum / count);
                on_frame[at] = 1;
            }
        }
    }

    std::vector<float> seen;
    seen.reserve(values.size());
    for (std::size_t k = 0; k < values.size(); ++k) {
        if (on_frame[k] != 0) {
            seen.push_back(values[k]);
        }
    }
    out.covered = static_cast<double>(seen.size()) /
        static_cast<double>(values.size());
    if (seen.empty()) {
        return out;
    }
    out.sky = median_of(seen);
    for (float &v : seen) {
        v = static_cast<float>(std::fabs(v - out.sky));
    }
    out.noise = 1.4826 * median_of(seen);
    // A picture with no spread at all is shown mid-gray where it is on
    // the frame.
    const double unit = out.noise > 0.0 ? out.noise : 1.0;
    const double black = out.sky - 2.0 * unit;
    const double span = (stretch + 2.0) * unit;
    for (std::size_t k = 0; k < values.size(); ++k) {
        if (on_frame[k] == 0) {
            continue;
        }
        const double level = (values[k] - black) / span;
        out.pixels[k] = static_cast<unsigned char>(std::lround(
            255.0 * std::min(1.0, std::max(0.0, level))));
    }
    return out;
}

}  // namespace objectica
