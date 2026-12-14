// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/bad_pixels.cpp
// Purpose:       Implementation of bad pixel detection and repair.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "bad_pixels.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <string>

#include "parallel.hpp"

namespace objectica {

namespace {

constexpr long k_tile = 64;

// The median of `v`, the mean of the middle 2 for an even count. The values
// are reordered. `v` must not be empty.
double
median_of(std::vector<float> &v)
{
    const std::size_t n = v.size();
    const std::size_t mid = n / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(mid), v.end());
    double m = v[mid];
    if (n % 2 == 0) {
        const float below =
            *std::max_element(v.begin(), v.begin() + static_cast<long>(mid));
        m = (m + below) / 2.0;
    }
    return m;
}

// The pixels of one tile, optionally only those at mosaic position
// (dx, dy) with a step of 2.
void
gather(const Image &image, long x0, long y0, long x1, long y1, long step,
    long dx, long dy, std::vector<float> &out)
{
    out.clear();
    // First row and column of the tile that sit on the wanted position.
    const long ys = y0 + ((dy - y0 % step) % step + step) % step;
    const long xs = x0 + ((dx - x0 % step) % step + step) % step;
    for (long y = ys; y < y1; y += step) {
        const float *row = image.pixels.data() +
            static_cast<std::size_t>(y * image.width);
        for (long x = xs; x < x1; x += step) {
            out.push_back(row[x]);
        }
    }
}

// Throws std::runtime_error naming `what` unless the image has a positive size
// and a pixel for every position.
void
require_pixels(const Image &image, const char *what)
{
    if (image.pixels.size() !=
        static_cast<std::size_t>(image.width * image.height) ||
        image.width <= 0 || image.height <= 0) {
        throw std::runtime_error(std::string("the ") + what +
            " holds no pixels");
    }
}

}  // namespace

// Marks hot pixels from the dark and pixels of abnormal response from the
// flat, each judged against the median of its 64 x 64 tile, and counts them.
Bad_pixel_map
find_bad_pixels(const Image *dark, double dark_adu_scale, const Image *flat,
    const Bad_pixel_options &options)
{
    if (dark == nullptr && flat == nullptr) {
        throw std::runtime_error(
            "a bad pixel map needs a master dark or a master flat");
    }
    if (dark != nullptr) {
        require_pixels(*dark, "master dark");
    }
    if (flat != nullptr) {
        require_pixels(*flat, "master flat");
    }
    if (dark != nullptr && flat != nullptr &&
        (dark->width != flat->width || dark->height != flat->height)) {
        throw std::runtime_error(
            "the master dark and master flat differ in size");
    }
    const Image &any = dark != nullptr ? *dark : *flat;
    Bad_pixel_map map;
    map.width = any.width;
    map.height = any.height;
    map.flags.assign(static_cast<std::size_t>(map.width * map.height), 0);
    const long width = map.width;
    const long height = map.height;
    const long tile_rows = (height + k_tile - 1) / k_tile;
    const long step = options.cfa ? 2 : 1;

    std::atomic<long> hot(0), low(0), high(0);
    parallel_ranges(tile_rows, options.threads, [&](long begin, long end) {
        std::vector<float> values;
        std::vector<float> deviations;
        long local_hot = 0, local_low = 0, local_high = 0;
        for (long ty = begin; ty < end; ++ty) {
            const long y0 = ty * k_tile;
            const long y1 = std::min(height, y0 + k_tile);
            for (long x0 = 0; x0 < width; x0 += k_tile) {
                const long x1 = std::min(width, x0 + k_tile);
                if (dark != nullptr) {
                    gather(*dark, x0, y0, x1, y1, 1, 0, 0, values);
                    const double median = median_of(values);
                    deviations.resize(values.size());
                    for (std::size_t i = 0; i < values.size(); ++i) {
                        deviations[i] = static_cast<float>(
                            std::fabs(values[i] - median));
                    }
                    const double sigma = 1.4826 * median_of(deviations);
                    // Both limits are in the dark's own units.
                    const double limit = median + std::max(
                        options.hot_adu / dark_adu_scale,
                        options.hot_sigma * sigma);
                    for (long y = y0; y < y1; ++y) {
                        const std::size_t row =
                            static_cast<std::size_t>(y * width);
                        for (long x = x0; x < x1; ++x) {
                            const std::size_t at =
                                row + static_cast<std::size_t>(x);
                            if (dark->pixels[at] > limit) {
                                map.flags[at] |= k_bad_hot;
                                ++local_hot;
                            }
                        }
                    }
                }
                if (flat != nullptr) {
                    for (long dy = 0; dy < step; ++dy) {
                        for (long dx = 0; dx < step; ++dx) {
                            gather(*flat, x0, y0, x1, y1, step, dx, dy,
                                values);
                            if (values.empty()) {
                                continue;
                            }
                            const double median = median_of(values);
                            if (!(median > 0.0)) {
                                continue;
                            }
                            const long ys = y0 +
                                ((dy - y0 % step) % step + step) % step;
                            const long xs = x0 +
                                ((dx - x0 % step) % step + step) % step;
                            for (long y = ys; y < y1; y += step) {
                                for (long x = xs; x < x1; x += step) {
                                    const std::size_t at =
                                        static_cast<std::size_t>(
                                        y * width + x);
                                    const double r =
                                        flat->pixels[at] / median;
                                    if (r < options.flat_low) {
                                        map.flags[at] |= k_bad_low_response;
                                        ++local_low;
                                    } else if (r > options.flat_high) {
                                        map.flags[at] |=
                                            k_bad_high_response;
                                        ++local_high;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        hot += local_hot;
        low += local_low;
        high += local_high;
    });
    map.hot = hot;
    map.low_response = low;
    map.high_response = high;
    return map;
}

// Replaces each marked pixel by the median of its good neighbors, and marks as
// unrepaired any that has fewer than 3 within 2 rings.
Repair_result
repair_bad_pixels(Image &image, Bad_pixel_map &map,
    const Bad_pixel_options &options)
{
    if (image.width != map.width || image.height != map.height ||
        image.pixels.size() != map.flags.size()) {
        throw std::runtime_error("the bad pixel map is " +
            std::to_string(map.width) + " x " + std::to_string(map.height) +
            " but the image is " + std::to_string(image.width) + " x " +
            std::to_string(image.height));
    }
    const long width = image.width;
    const long height = image.height;
    const long step = options.cfa ? 2 : 1;
    // Flags as they stand before any repair. Neighbors are judged by this
    // copy, so marking a pixel unrepaired cannot affect another thread's
    // reading, and only good pixels are ever read from the image, which the
    // repairs never write to.
    const std::vector<std::uint8_t> before = map.flags;

    std::atomic<long> repaired(0), unrepaired(0);
    parallel_ranges(height, options.threads, [&](long begin, long end) {
        float good[24];
        long local_repaired = 0, local_unrepaired = 0;
        for (long y = begin; y < end; ++y) {
            for (long x = 0; x < width; ++x) {
                const std::size_t at =
                    static_cast<std::size_t>(y * width + x);
                if (before[at] == 0) {
                    continue;
                }
                int count = 0;
                // Ring 1 is the 8 nearest of the pixel's kind; ring 2 the
                // 16 beyond them.
                for (long ring = 1; ring <= 2 && count < 3; ++ring) {
                    for (long j = -ring; j <= ring; ++j) {
                        for (long i = -ring; i <= ring; ++i) {
                            if (std::max(std::labs(i), std::labs(j)) !=
                                ring) {
                                continue;
                            }
                            const long nx = x + i * step;
                            const long ny = y + j * step;
                            if (nx < 0 || ny < 0 || nx >= width ||
                                ny >= height) {
                                continue;
                            }
                            const std::size_t n =
                                static_cast<std::size_t>(ny * width + nx);
                            if (before[n] == 0) {
                                good[count++] = image.pixels[n];
                            }
                        }
                    }
                }
                if (count < 3) {
                    map.flags[at] |= k_bad_unrepaired;
                    ++local_unrepaired;
                    continue;
                }
                std::sort(good, good + count);
                image.pixels[at] = count % 2 == 1 ? good[count / 2] :
                    (good[count / 2 - 1] + good[count / 2]) / 2.0f;
                ++local_repaired;
            }
        }
        repaired += local_repaired;
        unrepaired += local_unrepaired;
    });
    Repair_result out;
    out.repaired = repaired;
    out.unrepaired = unrepaired;
    return out;
}

}  // namespace objectica
