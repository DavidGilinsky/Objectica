// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/background.cpp
// Purpose:       Estimates the sky and the noise on a mesh of cells, smooths
//                the mesh, and interpolates it.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "background.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "parallel.hpp"

namespace objectica {

namespace {

// The scatter of a normal distribution is 1.4826 times its median absolute
// deviation.
constexpr double k_mad_to_sigma = 1.4826;

// The median of the values, which are reordered. An even count gives the
// mean of the 2 middle values. `v` must not be empty.
float
median_of(std::vector<float> &v)
{
    const std::size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(mid), v.end());
    float m = v[mid];
    if (v.size() % 2 == 0) {
        const float below =
            *std::max_element(v.begin(), v.begin() + static_cast<long>(mid));
        m = 0.5f * (m + below);
    }
    return m;
}

// The median and robust scatter of the values after those far from the
// median are set aside. `values` is reordered and may shrink.
void
clipped_stats(std::vector<float> &values, std::vector<float> &scratch,
    const Background_options &options, float &sky, float &noise)
{
    for (int round = 0; round < options.clip_rounds; ++round) {
        const float med = median_of(values);
        scratch.resize(values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            scratch[i] = std::fabs(values[i] - med);
        }
        const float sigma =
            static_cast<float>(k_mad_to_sigma) * median_of(scratch);
        sky = med;
        noise = sigma;
        if (!(sigma > 0.0f)) {
            return;
        }
        const float lo = med - static_cast<float>(options.clip_sigma) * sigma;
        const float hi = med + static_cast<float>(options.clip_sigma) * sigma;
        const auto keep_end = std::partition(values.begin(), values.end(),
            [lo, hi](float v) {
                return v >= lo && v <= hi;
            });
        if (keep_end == values.end()) {
            return;
        }
        values.erase(keep_end, values.end());
    }
}

// Replaces each cell by the median of itself and its neighbors, so a cell
// on a galaxy or a bright star takes the level around it. A neighbor counts
// only together with the one opposite it: on a sloped sky such a pair
// averages to the cell's own level, where a lone neighbor at the frame's
// edge would pull the result toward the interior. The price is that a
// corner cell has no pairs and keeps its own value. A cell without an
// estimate takes the median of whatever neighbors have one.
std::vector<float>
median_3x3(const std::vector<float> &grid, long nx, long ny)
{
    const auto value = [&](long i, long j) {
        if (i < 0 || j < 0 || i >= nx || j >= ny) {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return grid[static_cast<std::size_t>(j * nx + i)];
    };
    // The 4 pairs of opposite neighbors.
    static const long k_pairs[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
    std::vector<float> out(grid.size(),
        std::numeric_limits<float>::quiet_NaN());
    std::vector<float> near;
    for (long j = 0; j < ny; ++j) {
        for (long i = 0; i < nx; ++i) {
            near.clear();
            const float own = value(i, j);
            if (std::isnan(own)) {
                for (long dj = -1; dj <= 1; ++dj) {
                    for (long di = -1; di <= 1; ++di) {
                        const float v = value(i + di, j + dj);
                        if (!std::isnan(v)) {
                            near.push_back(v);
                        }
                    }
                }
            } else {
                near.push_back(own);
                for (const auto &pair : k_pairs) {
                    const float a = value(i + pair[0], j + pair[1]);
                    const float b = value(i - pair[0], j - pair[1]);
                    if (!std::isnan(a) && !std::isnan(b)) {
                        near.push_back(a);
                        near.push_back(b);
                    }
                }
            }
            if (!near.empty()) {
                out[static_cast<std::size_t>(j * nx + i)] = median_of(near);
            }
        }
    }
    return out;
}

// Gives every cell still without a value the mean of its neighbors that
// have one, spreading outward until none is left.
void
fill_gaps(std::vector<float> &grid, long nx, long ny)
{
    for (;;) {
        std::vector<float> next = grid;
        bool gap = false;
        bool progress = false;
        for (long j = 0; j < ny; ++j) {
            for (long i = 0; i < nx; ++i) {
                const std::size_t at = static_cast<std::size_t>(j * nx + i);
                if (!std::isnan(grid[at])) {
                    continue;
                }
                double sum = 0.0;
                int n = 0;
                for (long dj = -1; dj <= 1; ++dj) {
                    for (long di = -1; di <= 1; ++di) {
                        const long ii = i + di;
                        const long jj = j + dj;
                        if (ii < 0 || jj < 0 || ii >= nx || jj >= ny) {
                            continue;
                        }
                        const float v =
                            grid[static_cast<std::size_t>(jj * nx + ii)];
                        if (!std::isnan(v)) {
                            sum += v;
                            ++n;
                        }
                    }
                }
                if (n > 0) {
                    next[at] = static_cast<float>(sum / n);
                    progress = true;
                } else {
                    gap = true;
                }
            }
        }
        grid.swap(next);
        if (!gap || !progress) {
            return;
        }
    }
}

// Cell boundaries along one axis: whole cells, with the last one taking
// what is left over, so no cell is smaller than the size asked for.
std::vector<long>
cell_edges(long length, int cell)
{
    const long n = std::max(1L, length / cell);
    std::vector<long> edges(static_cast<std::size_t>(n + 1));
    for (long i = 0; i < n; ++i) {
        edges[static_cast<std::size_t>(i)] = i * cell;
    }
    edges[static_cast<std::size_t>(n)] = length;
    return edges;
}

// The pair of mesh points to interpolate between and the weight of the
// second. The weight runs outside 0 to 1 beyond the outermost centers.
void
bracket(const std::vector<double> &centers, double at, std::size_t &lower,
    double &weight)
{
    if (centers.size() < 2) {
        lower = 0;
        weight = 0.0;
        return;
    }
    const auto above =
        std::upper_bound(centers.begin(), centers.end(), at);
    long i = static_cast<long>(above - centers.begin()) - 1;
    i = std::max(0L, std::min(i, static_cast<long>(centers.size()) - 2));
    lower = static_cast<std::size_t>(i);
    weight = (at - centers[lower]) / (centers[lower + 1] - centers[lower]);
}

// A mesh grid's value at pixel (x, y), linear between cell centers in each
// axis. With `extend` the slope of the outermost 2 cells continues to the
// image's edge; without it the nearest cell's value is held there.
float
interpolate(const Background &bg, const std::vector<float> &grid, double x,
    double y, bool extend)
{
    std::size_t i = 0;
    std::size_t j = 0;
    double tx = 0.0;
    double ty = 0.0;
    bracket(bg.xs, x, i, tx);
    bracket(bg.ys, y, j, ty);
    if (!extend) {
        tx = std::max(0.0, std::min(1.0, tx));
        ty = std::max(0.0, std::min(1.0, ty));
    }
    const std::size_t nx = static_cast<std::size_t>(bg.nx);
    const std::size_t i1 = std::min(i + 1, nx - 1);
    const std::size_t j1 = std::min(j + 1, static_cast<std::size_t>(bg.ny) - 1);
    const double top = grid[j * nx + i] * (1.0 - tx) + grid[j * nx + i1] * tx;
    const double bottom =
        grid[j1 * nx + i] * (1.0 - tx) + grid[j1 * nx + i1] * tx;
    return static_cast<float>(top * (1.0 - ty) + bottom * ty);
}

}  // namespace

// The sky at pixel (x, y), with the slope continued past the outermost
// cell centers.
float
Background::sky_at(double x, double y) const
{
    return interpolate(*this, sky, x, y, true);
}

// The noise at pixel (x, y), held at the nearest cell's value past the
// outermost cell centers.
float
Background::noise_at(double x, double y) const
{
    return interpolate(*this, noise, x, y, false);
}

// Takes a clipped median and robust scatter in each mesh cell, smooths
// the mesh with a median over neighbors, and fills cells that had too few
// usable pixels from their neighbors. Throws also for a cell under 8
// pixels.
Background
estimate_background(const Image &image,
    const std::vector<std::uint8_t> *flags, const Background_options &options)
{
    const std::size_t count =
        static_cast<std::size_t>(image.width * image.height);
    if (options.cell < 8) {
        throw std::runtime_error("background: a mesh cell must be at least "
                                 "8 pixels across");
    }
    if (image.width < options.cell || image.height < options.cell ||
        image.pixels.size() != count) {
        throw std::runtime_error("background: the image is smaller than one "
                                 "mesh cell");
    }
    if (flags != nullptr && flags->size() != count) {
        throw std::runtime_error(
            "background: the flags do not match the image's size");
    }

    Background bg;
    bg.width = image.width;
    bg.height = image.height;
    const std::vector<long> ex = cell_edges(image.width, options.cell);
    const std::vector<long> ey = cell_edges(image.height, options.cell);
    bg.nx = static_cast<long>(ex.size()) - 1;
    bg.ny = static_cast<long>(ey.size()) - 1;
    for (long i = 0; i < bg.nx; ++i) {
        const std::size_t k = static_cast<std::size_t>(i);
        bg.xs.push_back(0.5 * static_cast<double>(ex[k] + ex[k + 1] - 1));
    }
    for (long j = 0; j < bg.ny; ++j) {
        const std::size_t k = static_cast<std::size_t>(j);
        bg.ys.push_back(0.5 * static_cast<double>(ey[k] + ey[k + 1] - 1));
    }

    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> raw_sky(static_cast<std::size_t>(bg.nx * bg.ny), nan);
    std::vector<float> raw_noise(raw_sky.size(), nan);
    parallel_ranges(bg.nx * bg.ny, options.threads,
        [&](long begin, long end) {
            std::vector<float> values;
            std::vector<float> scratch;
            for (long c = begin; c < end; ++c) {
                const std::size_t ci = static_cast<std::size_t>(c % bg.nx);
                const std::size_t cj = static_cast<std::size_t>(c / bg.nx);
                values.clear();
                for (long y = ey[cj]; y < ey[cj + 1]; ++y) {
                    for (long x = ex[ci]; x < ex[ci + 1]; ++x) {
                        const std::size_t at =
                            static_cast<std::size_t>(y * image.width + x);
                        const float v = image.pixels[at];
                        if (flags != nullptr && (*flags)[at] != 0) {
                            continue;
                        }
                        if (std::isfinite(v)) {
                            values.push_back(v);
                        }
                    }
                }
                const double area = static_cast<double>(
                    (ey[cj + 1] - ey[cj]) * (ex[ci + 1] - ex[ci]));
                if (static_cast<double>(values.size()) <
                    options.min_usable * area) {
                    continue;
                }
                float sky = nan;
                float noise = nan;
                clipped_stats(values, scratch, options, sky, noise);
                raw_sky[static_cast<std::size_t>(c)] = sky;
                raw_noise[static_cast<std::size_t>(c)] = noise;
            }
        });

    for (float v : raw_sky) {
        bg.cells_filled += std::isnan(v);
    }
    if (bg.cells_filled == bg.nx * bg.ny) {
        throw std::runtime_error("background: no mesh cell has enough usable "
                                 "pixels");
    }
    bg.sky = median_3x3(raw_sky, bg.nx, bg.ny);
    bg.noise = median_3x3(raw_noise, bg.nx, bg.ny);
    fill_gaps(bg.sky, bg.nx, bg.ny);
    fill_gaps(bg.noise, bg.nx, bg.ny);

    std::vector<float> copy = bg.sky;
    bg.median_sky = median_of(copy);
    copy = bg.noise;
    bg.median_noise = median_of(copy);
    return bg;
}

// Evaluates `sky_at` at every pixel, rows shared among `threads` threads
// (0 means all).
Image
render_sky(const Background &background, unsigned threads)
{
    Image out;
    out.width = background.width;
    out.height = background.height;
    out.pixels.assign(
        static_cast<std::size_t>(out.width * out.height), 0.0f);
    parallel_ranges(out.height, threads, [&](long begin, long end) {
        for (long y = begin; y < end; ++y) {
            for (long x = 0; x < out.width; ++x) {
                out.pixels[static_cast<std::size_t>(y * out.width + x)] =
                    background.sky_at(static_cast<double>(x),
                        static_cast<double>(y));
            }
        }
    });
    return out;
}

}  // namespace objectica
