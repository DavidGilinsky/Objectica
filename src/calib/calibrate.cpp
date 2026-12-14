// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/calibrate.cpp
// Purpose:       Implementation of calibrate().
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "calibrate.hpp"

#include <atomic>
#include <stdexcept>
#include <string>

#include "parallel.hpp"

namespace objectica {

namespace {

// Throws std::runtime_error naming `what` ("dark") if the master's size
// differs from the light's or it holds no pixels. A master with no image
// passes.
void
require_same_size(const Image &light, const Master &master, const char *what)
{
    if (master.image == nullptr) {
        return;
    }
    if (master.image->width != light.width ||
        master.image->height != light.height) {
        throw std::runtime_error(std::string("master ") + what + " is " +
            std::to_string(master.image->width) + " x " +
            std::to_string(master.image->height) + " but the light is " +
            std::to_string(light.width) + " x " +
            std::to_string(light.height));
    }
    if (master.image->pixels.size() != light.pixels.size()) {
        throw std::runtime_error(std::string("master ") + what +
            " holds no pixels");
    }
}

}  // namespace

// Numbers the 4 cell positions from 0 in order of first appearance, positions
// of the same letter sharing a number: "RGGB" gives 0, 1, 1, 2.
std::array<int, 4>
cfa_groups(const char cell[4])
{
    std::array<int, 4> group = {0, 0, 0, 0};
    int next = 0;
    for (int i = 0; i < 4; ++i) {
        int found = -1;
        for (int j = 0; j < i; ++j) {
            if (cell[j] == cell[i]) {
                found = group[static_cast<std::size_t>(j)];
                break;
            }
        }
        group[static_cast<std::size_t>(i)] = found >= 0 ? found : next++;
    }
    return group;
}

// Subtracts the dark (or, with no dark, the bias) scaled to camera units, then
// divides by the flat over its group mean. Throws std::runtime_error for a
// master of the wrong size or a flat with a group mean that is not above 0.
Calibration_result
calibrate(const Image &light, const Master &bias, const Master &dark,
    const Master &flat, const Calibration_options &options)
{
    require_same_size(light, bias, "bias");
    require_same_size(light, dark, "dark");
    require_same_size(light, flat, "flat");

    Calibration_result out;
    out.image.width = light.width;
    out.image.height = light.height;
    out.image.pixels.resize(light.pixels.size());
    const long width = light.width;
    const long height = light.height;

    // Mean of the flat per cell position. Summed in double, one partial sum
    // per row range, so the result does not depend on the thread count
    // beyond the last bits.
    if (flat.image != nullptr) {
        const unsigned threads = options.threads == 0 ?
            thread_limit() : std::min(options.threads, thread_limit());
        std::vector<std::array<double, 4>> sums(threads + 1,
            std::array<double, 4>{0.0, 0.0, 0.0, 0.0});
        std::atomic<unsigned> next_slot(0);
        parallel_ranges(height, threads, [&](long begin, long end) {
            std::array<double, 4> local = {0.0, 0.0, 0.0, 0.0};
            for (long y = begin; y < end; ++y) {
                const float *row = flat.image->pixels.data() +
                    static_cast<std::size_t>(y * width);
                const int base = static_cast<int>(y % 2) * 2;
                for (long x = 0; x < width; ++x) {
                    local[static_cast<std::size_t>(base + (x % 2))] += row[x];
                }
            }
            sums[next_slot.fetch_add(1)] = local;
        });
        std::array<double, 4> total = {0.0, 0.0, 0.0, 0.0};
        for (const auto &s : sums) {
            for (std::size_t i = 0; i < 4; ++i) {
                total[i] += s[i];
            }
        }
        // How many pixels fall on each cell position.
        const double even_cols = static_cast<double>((width + 1) / 2);
        const double odd_cols = static_cast<double>(width / 2);
        const double even_rows = static_cast<double>((height + 1) / 2);
        const double odd_rows = static_cast<double>(height / 2);
        const double counts[4] = {even_cols * even_rows, odd_cols * even_rows,
            even_cols * odd_rows, odd_cols * odd_rows};
        for (std::size_t i = 0; i < 4; ++i) {
            double group_sum = 0.0;
            double group_count = 0.0;
            for (std::size_t j = 0; j < 4; ++j) {
                if (options.flat_group[j] == options.flat_group[i]) {
                    group_sum += total[j];
                    group_count += counts[j];
                }
            }
            out.flat_means[i] = group_count > 0.0 ? group_sum / group_count :
                0.0;
        }
        for (double m : out.flat_means) {
            if (!(m > 0.0)) {
                throw std::runtime_error(
                    "master flat has a zero or negative mean");
            }
        }
    }

    const Master &subtract = dark.image != nullptr ? dark : bias;
    std::atomic<long> floor_pixels(0);
    std::atomic<long> negative_pixels(0);
    parallel_ranges(height, options.threads, [&](long begin, long end) {
        long local_floor = 0;
        long local_negative = 0;
        for (long y = begin; y < end; ++y) {
            const std::size_t offset = static_cast<std::size_t>(y * width);
            const float *in = light.pixels.data() + offset;
            float *result = out.image.pixels.data() + offset;
            const float *sub = subtract.image != nullptr ?
                subtract.image->pixels.data() + offset : nullptr;
            const float *fl = flat.image != nullptr ?
                flat.image->pixels.data() + offset : nullptr;
            const int base = static_cast<int>(y % 2) * 2;
            for (long x = 0; x < width; ++x) {
                double v = in[x];
                if (sub != nullptr) {
                    v -= static_cast<double>(sub[x]) * subtract.adu_scale;
                }
                if (v < 0.0) {
                    ++local_negative;
                }
                if (fl != nullptr) {
                    const double mean = out.flat_means[
                        static_cast<std::size_t>(base + (x % 2))];
                    const double f = fl[x];
                    if (f > options.flat_floor * mean) {
                        v *= mean / f;
                    } else {
                        ++local_floor;
                    }
                }
                result[x] = static_cast<float>(v);
            }
        }
        floor_pixels += local_floor;
        negative_pixels += local_negative;
    });
    out.flat_floor_pixels = floor_pixels;
    out.negative_pixels = negative_pixels;
    return out;
}

}  // namespace objectica
