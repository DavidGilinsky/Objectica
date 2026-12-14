// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/master.cpp
// Purpose:       Implementation of master frame building.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "master.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>

#include "parallel.hpp"

namespace objectica {

// Combines one pixel's values across frames: the value, the mean of 2, the
// median of 3, or for 4 or more the mean of those within `sigma` robust
// standard deviations of the median. A count of 0 or less gives 0.
float
combine_pixel(float *values, int count, double sigma, long &rejected)
{
    if (count <= 0) {
        return 0.0f;
    }
    if (count == 1) {
        return values[0];
    }
    if (count == 2) {
        return (values[0] + values[1]) / 2.0f;
    }
    std::sort(values, values + count);
    const double median = count % 2 == 1 ? values[count / 2] :
        (static_cast<double>(values[count / 2 - 1]) + values[count / 2]) /
        2.0;
    if (count == 3) {
        return static_cast<float>(median);
    }
    // Median absolute deviation. The values are sorted, so their distances
    // from the median come out in increasing order by stepping outward from
    // the middle, taking the nearer of the 2 neighbors each time. The MAD is
    // the middle one of those distances (the mean of the middle 2 for an
    // even count).
    int below = (count - 1) / 2;
    int above = below + 1;
    const int last = count / 2;    // index of the upper middle distance
    double mad = 0.0;
    double previous = 0.0;
    for (int k = 0; k <= last; ++k) {
        const double d_below = below >= 0 ? median - values[below] : 1e300;
        const double d_above = above < count ? values[above] - median : 1e300;
        previous = mad;
        if (d_below <= d_above) {
            mad = d_below;
            --below;
        } else {
            mad = d_above;
            ++above;
        }
    }
    if (count % 2 == 0) {
        mad = (mad + previous) / 2.0;
    }
    double robust = 1.4826 * mad;
    const double floor = std::max(1e-6, 0.001 * std::fabs(median));
    if (robust < floor) {
        robust = floor;
    }
    const double limit = sigma * robust;
    double sum = 0.0;
    int kept = 0;
    for (int i = 0; i < count; ++i) {
        if (std::fabs(values[i] - median) <= limit) {
            sum += values[i];
            ++kept;
        }
    }
    rejected += count - kept;
    return static_cast<float>(sum / kept);
}

namespace {

// Group means of one flat, after subtraction, read strip by strip.
std::array<double, 4>
flat_means(Row_source &source, const Master_options &options, long strip)
{
    const long width = source.width();
    const long height = source.height();
    std::vector<float> rows(static_cast<std::size_t>(strip * width));
    std::array<double, 4> sums = {0.0, 0.0, 0.0, 0.0};
    for (long y0 = 0; y0 < height; y0 += strip) {
        const long n = std::min(strip, height - y0);
        source.read_rows(y0, n, rows.data());
        for (long r = 0; r < n; ++r) {
            const long y = y0 + r;
            const float *row = rows.data() +
                static_cast<std::size_t>(r * width);
            const float *sub = options.subtract != nullptr ?
                options.subtract->pixels.data() +
                static_cast<std::size_t>(y * width) : nullptr;
            const int base = static_cast<int>(y % 2) * 2;
            for (long x = 0; x < width; ++x) {
                double v = row[x];
                if (sub != nullptr) {
                    v -= static_cast<double>(sub[x]) *
                        options.subtract_adu_scale;
                }
                sums[static_cast<std::size_t>(base + (x % 2))] += v;
            }
        }
    }
    const double even_cols = static_cast<double>((width + 1) / 2);
    const double odd_cols = static_cast<double>(width / 2);
    const double even_rows = static_cast<double>((height + 1) / 2);
    const double odd_rows = static_cast<double>(height / 2);
    const double counts[4] = {even_cols * even_rows, odd_cols * even_rows,
        even_cols * odd_rows, odd_cols * odd_rows};
    std::array<double, 4> means = {0.0, 0.0, 0.0, 0.0};
    for (std::size_t i = 0; i < 4; ++i) {
        double group_sum = 0.0;
        double group_count = 0.0;
        for (std::size_t j = 0; j < 4; ++j) {
            if (options.flat_group[j] == options.flat_group[i]) {
                group_sum += sums[j];
                group_count += counts[j];
            }
        }
        means[i] = group_count > 0.0 ? group_sum / group_count : 0.0;
    }
    return means;
}

// The number as short text (printf's %g).
std::string
number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

// Checks the sizes, finds each flat's group means when normalizing, then reads
// a strip of rows from every frame at a time and combines it pixel by pixel.
Master_result
build_master(const std::vector<Row_source *> &sources,
    const Master_options &options, bool read_in_parallel)
{
    if (sources.empty()) {
        throw std::runtime_error("no frames to combine");
    }
    const long width = sources[0]->width();
    const long height = sources[0]->height();
    for (std::size_t i = 1; i < sources.size(); ++i) {
        if (sources[i]->width() != width || sources[i]->height() != height) {
            throw std::runtime_error("frame " + std::to_string(i + 1) +
                " is " + std::to_string(sources[i]->width()) + " x " +
                std::to_string(sources[i]->height()) + " but the first is " +
                std::to_string(width) + " x " + std::to_string(height));
        }
    }
    if (options.subtract != nullptr &&
        (options.subtract->width != width ||
        options.subtract->height != height ||
        options.subtract->pixels.size() !=
        static_cast<std::size_t>(width * height))) {
        throw std::runtime_error("the frame to subtract is not " +
            std::to_string(width) + " x " + std::to_string(height));
    }

    const long count = static_cast<long>(sources.size());
    const unsigned read_threads = read_in_parallel ? options.threads : 1;

    // How many rows of every frame fit in the buffer at once.
    const std::size_t row_bytes = static_cast<std::size_t>(width) *
        sizeof(float) * static_cast<std::size_t>(count);
    long strip = static_cast<long>(options.buffer_bytes / row_bytes);
    strip = std::max(1L, std::min(strip, height));

    Master_result out;
    out.frames = static_cast<int>(count);
    out.image.width = width;
    out.image.height = height;
    out.image.pixels.resize(static_cast<std::size_t>(width * height));

    if (options.normalize) {
        out.frame_means.resize(static_cast<std::size_t>(count));
        const long means_strip =
            std::max(1L, std::min<long>(256, height));
        parallel_ranges(count, read_threads, [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                out.frame_means[static_cast<std::size_t>(i)] = flat_means(
                    *sources[static_cast<std::size_t>(i)], options,
                    means_strip);
            }
        });
        for (std::size_t i = 0; i < out.frame_means.size(); ++i) {
            for (double m : out.frame_means[i]) {
                if (!(m > 0.0)) {
                    throw std::runtime_error("flat " + std::to_string(i + 1) +
                        " has a zero or negative mean after subtraction");
                }
            }
        }
    }

    // buffer[frame][row in strip][x]
    std::vector<float> buffer(static_cast<std::size_t>(count) *
        static_cast<std::size_t>(strip) * static_cast<std::size_t>(width));
    const std::size_t frame_span =
        static_cast<std::size_t>(strip) * static_cast<std::size_t>(width);
    std::atomic<long> rejected(0);

    for (long y0 = 0; y0 < height; y0 += strip) {
        const long n = std::min(strip, height - y0);
        parallel_ranges(count, read_threads, [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                sources[static_cast<std::size_t>(i)]->read_rows(y0, n,
                    buffer.data() + static_cast<std::size_t>(i) * frame_span);
            }
        });
        parallel_ranges(n, options.threads, [&](long begin, long end) {
            std::vector<float> values(static_cast<std::size_t>(count));
            long local_rejected = 0;
            for (long r = begin; r < end; ++r) {
                const long y = y0 + r;
                const float *sub = options.subtract != nullptr ?
                    options.subtract->pixels.data() +
                    static_cast<std::size_t>(y * width) : nullptr;
                const int base = static_cast<int>(y % 2) * 2;
                float *result = out.image.pixels.data() +
                    static_cast<std::size_t>(y * width);
                for (long x = 0; x < width; ++x) {
                    const std::size_t at = static_cast<std::size_t>(
                        r * width + x);
                    const std::size_t position =
                        static_cast<std::size_t>(base + (x % 2));
                    for (long i = 0; i < count; ++i) {
                        double v = buffer[static_cast<std::size_t>(i) *
                            frame_span + at];
                        if (sub != nullptr) {
                            v -= static_cast<double>(sub[x]) *
                                options.subtract_adu_scale;
                        }
                        if (options.normalize) {
                            v /= out.frame_means[
                                static_cast<std::size_t>(i)][position];
                        }
                        values[static_cast<std::size_t>(i)] =
                            static_cast<float>(v);
                    }
                    result[x] = combine_pixel(values.data(),
                        static_cast<int>(count), options.reject_sigma,
                        local_rejected);
                }
            }
            rejected += local_rejected;
        });
    }
    out.rejected_values = rejected;
    return out;
}

// Lists the reasons a set of frames should not be combined into a master of
// `type`, the things to look at, and the mean sensor temperature of the frames
// that state one. No frames at all is an error.
Input_check
check_master_inputs(const std::vector<Frame_meta> &metas,
    const std::vector<std::pair<long, long>> &sizes, Frame_type type)
{
    Input_check out;
    if (metas.empty()) {
        out.errors.push_back("no frames given");
        return out;
    }
    std::set<std::string> kinds, instruments, filters;
    std::set<std::pair<long, long>> size_set(sizes.begin(), sizes.end());
    std::set<double> gains, offsets, binnings, exposures;
    double temp_sum = 0.0, temp_min = 1e9, temp_max = -1e9;
    int temp_count = 0;
    int missing_gain = 0;
    for (const Frame_meta &m : metas) {
        kinds.insert(frame_type_name(m.frame_type));
        instruments.insert(m.instrument.value_or("(none)"));
        if (m.gain) {
            gains.insert(*m.gain);
        } else {
            ++missing_gain;
        }
        if (m.offset) {
            offsets.insert(*m.offset);
        }
        binnings.insert(m.binning.value_or(1.0));
        if (m.exposure_s) {
            // Programs write the same exposure with differing last digits.
            exposures.insert(std::round(*m.exposure_s * 100.0) / 100.0);
        }
        if (m.filter) {
            filters.insert(*m.filter);
        }
        if (m.ccd_temp_c) {
            temp_sum += *m.ccd_temp_c;
            temp_min = std::min(temp_min, *m.ccd_temp_c);
            temp_max = std::max(temp_max, *m.ccd_temp_c);
            ++temp_count;
        }
    }
    auto list = [](const std::set<double> &values) {
        std::string s;
        for (double v : values) {
            s += (s.empty() ? "" : ", ") + number(v);
        }
        return s;
    };
    if (kinds.size() != 1 || *kinds.begin() != frame_type_name(type)) {
        std::string s;
        for (const std::string &k : kinds) {
            s += (s.empty() ? "" : ", ") + k;
        }
        out.errors.push_back(std::string("the frames must all be ") +
            frame_type_name(type) + " frames; found: " + s);
    }
    if (size_set.size() != 1) {
        out.errors.push_back("the frames are of " +
            std::to_string(size_set.size()) + " different sizes");
    }
    if (instruments.size() != 1) {
        out.errors.push_back("the frames come from " +
            std::to_string(instruments.size()) + " different cameras");
    }
    if (gains.size() > 1) {
        out.errors.push_back("the frames differ in gain: " + list(gains));
    } else if (missing_gain > 0 && !gains.empty()) {
        out.warnings.push_back(std::to_string(missing_gain) +
            " frames state no gain");
    }
    if (offsets.size() > 1) {
        out.errors.push_back("the frames differ in offset: " +
            list(offsets));
    }
    if (binnings.size() > 1) {
        out.errors.push_back("the frames differ in binning: " +
            list(binnings));
    }
    if (type == Frame_type::Dark && exposures.size() != 1) {
        out.errors.push_back(exposures.empty() ?
            "the dark frames state no exposure" :
            "the dark frames differ in exposure: " + list(exposures));
    }
    if (type == Frame_type::Flat && filters.size() > 1) {
        out.warnings.push_back("the flats are of " +
            std::to_string(filters.size()) + " different filters");
    }
    if (temp_count > 0) {
        out.has_temp = true;
        out.mean_temp_c = temp_sum / temp_count;
        if (temp_max - temp_min > 1.0) {
            out.warnings.push_back("sensor temperatures range from " +
                number(temp_min) + " to " + number(temp_max) + " C");
        }
    }
    if (metas.size() < 10) {
        out.warnings.push_back("only " + std::to_string(metas.size()) +
            " frames; a master from so few is noisy");
    }
    return out;
}

}  // namespace objectica
