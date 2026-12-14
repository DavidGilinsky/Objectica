// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          frame_quality.cpp
// Purpose:       Whether a frame is fit to measure, judged from its
//                sources: a frame in which the telescope moved during the
//                exposure shows every star twice, the same step apart.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "frame_quality.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace objectica {

namespace {

struct Step {
    double dx = 0.0;
    double dy = 0.0;
    int first = 0;
    int second = 0;
};

}  // namespace

// Counts the steps between pairs of bright sources on 2 offset grids,
// takes the commonest, and calls the frame doubled when enough of the
// brightest sources have a partner that step away.
Frame_quality
judge_frame(const std::vector<Source> &sources,
    const Quality_options &options)
{
    Frame_quality out;
    // The brightest sources that have a position, whatever their flags:
    // on a doubled frame nearly every source is marked blended.
    std::vector<int> order;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const Source &s = sources[i];
        if ((s.flags & k_src_not_measured) == 0 && std::isfinite(s.x) &&
            std::isfinite(s.y) && s.flux > 0.0) {
            order.push_back(static_cast<int>(i));
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return sources[static_cast<std::size_t>(a)].flux >
            sources[static_cast<std::size_t>(b)].flux;
    });
    const std::size_t pool = static_cast<std::size_t>(options.brightest) *
        static_cast<std::size_t>(std::max(options.partner_factor, 1));
    if (order.size() > pool) {
        order.resize(pool);
    }
    const std::size_t bright = std::min(order.size(),
        static_cast<std::size_t>(options.brightest));
    out.looked_at = static_cast<int>(bright);
    if (out.looked_at < 2 * options.doubled_least) {
        return out;
    }
    out.judged = true;

    // Every step between 2 of them within reach, pointed one way round so
    // a pair gives 1 step, counted in squares twice the tolerance wide.
    // A step near a square's edge is caught by counting on a second grid
    // shifted by half a square.
    std::vector<Step> steps;
    for (std::size_t i = 0; i < bright; ++i) {
        const Source &a = sources[static_cast<std::size_t>(order[i])];
        for (std::size_t j = i + 1; j < order.size(); ++j) {
            const Source &b = sources[static_cast<std::size_t>(order[j])];
            double dx = b.x - a.x;
            double dy = b.y - a.y;
            if (std::fabs(dx) > options.reach ||
                std::fabs(dy) > options.reach) {
                continue;
            }
            int first = static_cast<int>(i);
            int second = static_cast<int>(j);
            if (dx < 0.0 || (dx == 0.0 && dy < 0.0)) {
                dx = -dx;
                dy = -dy;
                std::swap(first, second);
            }
            steps.push_back({dx, dy, first, second});
        }
    }
    const double square = 2.0 * options.tolerance;
    std::unordered_map<long long, int> counts;
    const auto key = [&](double dx, double dy, int grid) {
        const double shift = grid == 0 ? 0.0 : 0.5;
        const long long kx =
            static_cast<long long>(std::floor(dx / square + shift));
        const long long ky =
            static_cast<long long>(std::floor(dy / square + shift));
        return (kx * 1000003LL + ky) * 2LL + grid;
    };
    long long best_key = 0;
    int best = 0;
    for (const Step &s : steps) {
        for (int grid = 0; grid < 2; ++grid) {
            const long long k = key(s.dx, s.dy, grid);
            const int n = ++counts[k];
            if (n > best) {
                best = n;
                best_key = k;
            }
        }
    }
    if (best == 0) {
        return out;
    }
    // The commonest step, as the mean of the steps in its square, and the
    // sources that have a partner that step away.
    double sum_x = 0.0;
    double sum_y = 0.0;
    int in_square = 0;
    for (const Step &s : steps) {
        if (key(s.dx, s.dy, static_cast<int>(best_key & 1LL)) == best_key) {
            sum_x += s.dx;
            sum_y += s.dy;
            ++in_square;
        }
    }
    out.step_x = sum_x / in_square;
    out.step_y = sum_y / in_square;
    std::vector<char> has(bright, 0);
    for (const Step &s : steps) {
        if (std::hypot(s.dx - out.step_x, s.dy - out.step_y) <=
            options.tolerance) {
            if (static_cast<std::size_t>(s.first) < bright) {
                has[static_cast<std::size_t>(s.first)] = 1;
            }
            if (static_cast<std::size_t>(s.second) < bright) {
                has[static_cast<std::size_t>(s.second)] = 1;
            }
        }
    }
    for (char h : has) {
        out.with_partner += h;
    }
    out.doubled = out.with_partner >= options.doubled_least &&
        out.with_partner >= options.doubled_share * out.looked_at;
    if (out.doubled) {
        char buffer[240];
        std::snprintf(buffer, sizeof buffer, "the stars are doubled: %d of "
            "the %d brightest sources have a partner %.1f pixels away "
            "(%+.1f in x, %+.1f in y), as when the telescope moves during "
            "the exposure", out.with_partner, out.looked_at,
            std::hypot(out.step_x, out.step_y), out.step_x, out.step_y);
        out.verdict = buffer;
    }
    return out;
}

}  // namespace objectica
