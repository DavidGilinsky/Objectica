// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/find.cpp
// Purpose:       Smooths the detection image, marks what stands above the
//                noise, and divides it into sources.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "find.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "parallel.hpp"

namespace objectica {

namespace {

// A Gaussian sampled at whole pixels out to 3 standard deviations, with
// what is needed to use it at the image's edge, where part of it falls
// outside: per position along one axis, the sum of the weights inside and
// the sum of their squares.
struct Kernel {
    std::vector<double> weights;    // 2 * radius + 1
    long radius = 0;
    std::vector<double> sum;        // per position
    std::vector<double> sum_sq;
};

// The weights of a Gaussian of standard deviation `sigma` pixels, not
// normalized, out to 3 sigma (1 pixel at least). The edge sums are left
// empty.
Kernel
make_kernel(double sigma)
{
    Kernel k;
    k.radius = std::max(1L, static_cast<long>(std::ceil(3.0 * sigma)));
    for (long i = -k.radius; i <= k.radius; ++i) {
        k.weights.push_back(std::exp(
            -0.5 * static_cast<double>(i * i) / (sigma * sigma)));
    }
    return k;
}

// For each position along an axis of `length` pixels, the sum of the
// kernel's weights that fall inside the image and the sum of their
// squares.
void
edge_sums(const Kernel &k, long length, std::vector<double> &sum,
    std::vector<double> &sum_sq)
{
    sum.assign(static_cast<std::size_t>(length), 0.0);
    sum_sq.assign(static_cast<std::size_t>(length), 0.0);
    for (long p = 0; p < length; ++p) {
        for (long i = -k.radius; i <= k.radius; ++i) {
            if (p + i < 0 || p + i >= length) {
                continue;
            }
            const double w = k.weights[static_cast<std::size_t>(i + k.radius)];
            sum[static_cast<std::size_t>(p)] += w;
            sum_sq[static_cast<std::size_t>(p)] += w * w;
        }
    }
}

// What is known of one peak while islands are being divided. Peaks form
// sets: `parent` leads to the peak that absorbed this one.
struct Peak {
    float height = 0.0f;       // significance at the peak
    std::int32_t pixel = 0;    // where
    std::int32_t parent = 0;
    bool blended = false;
};

// The peak that stands for the set peak `i` belongs to, found by following
// `parent`. Paths are shortened on the way.
std::int32_t
root_of(std::vector<Peak> &peaks, std::int32_t i)
{
    while (peaks[static_cast<std::size_t>(i)].parent != i) {
        Peak &p = peaks[static_cast<std::size_t>(i)];
        p.parent = peaks[static_cast<std::size_t>(p.parent)].parent;
        i = p.parent;
    }
    return i;
}

struct Tally {
    long pixels = 0;
    long x_min = 0;
    long x_max = 0;
    long y_min = 0;
    long y_max = 0;
    double flux = 0.0;
    std::uint8_t flags = 0;
};

// The offset of a parabola's top from the middle of 3 equally spaced
// values, held within half a step.
double
parabola_offset(double before, double at, double after)
{
    const double curve = before - 2.0 * at + after;
    if (!(curve < 0.0)) {
        return 0.0;
    }
    return std::max(-0.5, std::min(0.5, 0.5 * (before - after) / curve));
}

}  // namespace

// Smooths the sky-subtracted detection image with a Gaussian of the
// expected star width, floods downward from the highest pixels above the
// grow threshold, and divides or merges peaks by the dip between them.
// Throws also when the width or a threshold is not positive, or the grow
// threshold is above the threshold.
Find_result
find_sources(const Detection_image &detection, const Background &background,
    const Find_options &options)
{
    const Image &image = detection.image;
    const long w = image.width;
    const long h = image.height;
    const std::size_t count = static_cast<std::size_t>(w * h);
    if (background.width != w || background.height != h) {
        throw std::runtime_error("source finding: the background does not "
                                 "belong to this detection image");
    }
    if (!(options.fwhm > 0.0) || !(options.threshold > 0.0) ||
        !(options.grow_threshold > 0.0) ||
        options.grow_threshold > options.threshold) {
        throw std::runtime_error("source finding: the star width and the "
            "thresholds must be positive, and the grow threshold no higher "
            "than the threshold");
    }

    // The star's width in detection pixels, as a Gaussian's sigma.
    const double sigma = options.fwhm / detection.step / 2.3548200450309493;
    Kernel kernel = make_kernel(sigma);
    std::vector<double> sum_x;
    std::vector<double> sq_x;
    std::vector<double> sum_y;
    std::vector<double> sq_y;
    edge_sums(kernel, w, sum_x, sq_x);
    edge_sums(kernel, h, sum_y, sq_y);

    // Sky-subtracted image, then smoothed along rows, then along columns.
    std::vector<float> flat(count);
    std::vector<float> rows(count);
    parallel_ranges(h, options.threads, [&](long begin, long end) {
        for (long y = begin; y < end; ++y) {
            for (long x = 0; x < w; ++x) {
                const std::size_t at = static_cast<std::size_t>(y * w + x);
                flat[at] = image.pixels[at] - background.sky_at(
                    static_cast<double>(x), static_cast<double>(y));
            }
            for (long x = 0; x < w; ++x) {
                double acc = 0.0;
                const long lo = std::max(-kernel.radius, -x);
                const long hi = std::min(kernel.radius, w - 1 - x);
                for (long i = lo; i <= hi; ++i) {
                    acc += kernel.weights[
                        static_cast<std::size_t>(i + kernel.radius)] *
                        flat[static_cast<std::size_t>(y * w + x + i)];
                }
                rows[static_cast<std::size_t>(y * w + x)] =
                    static_cast<float>(acc);
            }
        }
    });

    // `smooth` is the smoothed image in camera units; `signif` is that over
    // the noise the smoothing leaves. Averaging independent pixels with
    // weights k leaves noise of sqrt(sum k^2) / sum k times a pixel's.
    std::vector<float> smooth(count);
    std::vector<float> signif(count);
    parallel_ranges(h, options.threads, [&](long begin, long end) {
        for (long y = begin; y < end; ++y) {
            const long lo = std::max(-kernel.radius, -y);
            const long hi = std::min(kernel.radius, h - 1 - y);
            const std::size_t yy = static_cast<std::size_t>(y);
            for (long x = 0; x < w; ++x) {
                double acc = 0.0;
                for (long i = lo; i <= hi; ++i) {
                    acc += kernel.weights[
                        static_cast<std::size_t>(i + kernel.radius)] *
                        rows[static_cast<std::size_t>((y + i) * w + x)];
                }
                const std::size_t xx = static_cast<std::size_t>(x);
                const double norm = sum_x[xx] * sum_y[yy];
                const double left = std::sqrt(sq_x[xx] * sq_y[yy]) / norm;
                const double noise = background.noise_at(
                    static_cast<double>(x), static_cast<double>(y)) * left;
                const std::size_t at = static_cast<std::size_t>(y * w + x);
                smooth[at] = static_cast<float>(acc / norm);
                signif[at] = noise > 0.0 ?
                    static_cast<float>(acc / norm / noise) : 0.0f;
            }
        }
    });
    rows.clear();
    rows.shrink_to_fit();

    // Every pixel above the grow threshold, highest first. Ties go by
    // position so the result does not depend on the thread count.
    std::vector<std::int32_t> order;
    const float grow = static_cast<float>(options.grow_threshold);
    for (std::size_t i = 0; i < count; ++i) {
        if (signif[i] >= grow) {
            order.push_back(static_cast<std::int32_t>(i));
        }
    }
    std::sort(order.begin(), order.end(),
        [&](std::int32_t a, std::int32_t b) {
            const float sa = signif[static_cast<std::size_t>(a)];
            const float sb = signif[static_cast<std::size_t>(b)];
            return sa != sb ? sa > sb : a < b;
        });

    Find_result result;
    result.pixels_above_grow = static_cast<long>(order.size());

    // Flood from the top down. A pixel with no marked neighbor starts a new
    // peak. Otherwise it joins its highest neighbor's peak, and if it also
    // touches another peak, it is the highest point of the dip between the
    // two, which decides whether the lower peak stands as a source.
    std::vector<std::int32_t> owner(count, -1);
    std::vector<Peak> peaks;
    for (std::int32_t pixel : order) {
        const long x = pixel % w;
        const long y = pixel / w;
        const float here = signif[static_cast<std::size_t>(pixel)];
        std::int32_t near[8];
        int near_count = 0;
        std::int32_t best = -1;
        float best_height = 0.0f;
        for (long dy = -1; dy <= 1; ++dy) {
            for (long dx = -1; dx <= 1; ++dx) {
                const long nx = x + dx;
                const long ny = y + dy;
                if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= w ||
                    ny >= h) {
                    continue;
                }
                const std::size_t n = static_cast<std::size_t>(ny * w + nx);
                if (owner[n] < 0) {
                    continue;
                }
                near[near_count++] = owner[n];
                if (best < 0 || signif[n] > best_height) {
                    best = owner[n];
                    best_height = signif[n];
                }
            }
        }
        if (best < 0) {
            Peak p;
            p.height = here;
            p.pixel = pixel;
            p.parent = static_cast<std::int32_t>(peaks.size());
            owner[static_cast<std::size_t>(pixel)] = p.parent;
            peaks.push_back(p);
            continue;
        }
        std::int32_t mine = root_of(peaks, best);
        for (int i = 0; i < near_count; ++i) {
            const std::int32_t other = root_of(peaks, near[i]);
            mine = root_of(peaks, mine);
            if (other == mine) {
                continue;
            }
            Peak &a = peaks[static_cast<std::size_t>(mine)];
            Peak &b = peaks[static_cast<std::size_t>(other)];
            const bool a_lower = a.height < b.height;
            Peak &lower = a_lower ? a : b;
            const double rise = lower.height - here;
            const double needed = std::max(options.dip_sigma,
                options.dip_fraction * lower.height);
            if (rise < needed) {
                const std::int32_t keep = a_lower ? other : mine;
                lower.parent = keep;
                peaks[static_cast<std::size_t>(keep)].blended =
                    peaks[static_cast<std::size_t>(keep)].blended ||
                    lower.blended;
                ++result.absorbed;
                mine = keep;
            } else if (here >= options.blend_fraction * lower.height) {
                a.blended = true;
                b.blended = true;
            }
        }
        owner[static_cast<std::size_t>(pixel)] = root_of(peaks, mine);
    }

    // Add up each standing peak's pixels.
    std::vector<Tally> tallies(peaks.size());
    for (std::int32_t pixel : order) {
        const std::size_t at = static_cast<std::size_t>(pixel);
        const std::size_t r =
            static_cast<std::size_t>(root_of(peaks, owner[at]));
        const long x = pixel % w;
        const long y = pixel / w;
        Tally &t = tallies[r];
        if (t.pixels == 0) {
            t.x_min = x;
            t.x_max = x;
            t.y_min = y;
            t.y_max = y;
        }
        ++t.pixels;
        t.x_min = std::min(t.x_min, x);
        t.x_max = std::max(t.x_max, x);
        t.y_min = std::min(t.y_min, y);
        t.y_max = std::max(t.y_max, y);
        t.flux += flat[at];
        if ((detection.flags[at] & k_det_saturated) != 0) {
            t.flags |= k_src_saturated;
        }
        if ((detection.flags[at] & k_det_bad) != 0) {
            t.flags |= k_src_bad;
        }
        if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
            t.flags |= k_src_edge;
        }
    }

    const long step = detection.step;
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        const Peak &p = peaks[i];
        if (p.parent != static_cast<std::int32_t>(i)) {
            continue;
        }
        const Tally &t = tallies[i];
        if (p.height < static_cast<float>(options.threshold)) {
            ++result.dropped_faint;
            continue;
        }
        if (t.pixels < options.min_pixels) {
            ++result.dropped_small;
            continue;
        }
        const long px = p.pixel % w;
        const long py = p.pixel / w;
        const std::size_t at = static_cast<std::size_t>(p.pixel);
        double dx = 0.0;
        double dy = 0.0;
        if (px > 0 && px < w - 1) {
            dx = parabola_offset(smooth[at - 1], smooth[at], smooth[at + 1]);
        }
        if (py > 0 && py < h - 1) {
            const std::size_t row = static_cast<std::size_t>(w);
            dy = parabola_offset(smooth[at - row], smooth[at],
                smooth[at + row]);
        }
        Candidate c;
        c.x = detection.frame_x(static_cast<double>(px) + dx);
        c.y = detection.frame_y(static_cast<double>(py) + dy);
        c.snr = p.height;
        c.peak = smooth[at];
        c.flux = static_cast<float>(
            t.flux * detection.step * detection.step);
        c.pixels = t.pixels;
        c.x_min = step * t.x_min;
        c.x_max = step * t.x_max + step - 1;
        c.y_min = step * t.y_min;
        c.y_max = step * t.y_max + step - 1;
        c.flags = t.flags;
        if (p.blended) {
            c.flags |= k_src_blended;
        }
        result.sources.push_back(c);
    }
    std::sort(result.sources.begin(), result.sources.end(),
        [](const Candidate &a, const Candidate &b) {
            if (a.snr != b.snr) {
                return a.snr > b.snr;
            }
            return a.y != b.y ? a.y < b.y : a.x < b.x;
        });
    return result;
}

}  // namespace objectica
