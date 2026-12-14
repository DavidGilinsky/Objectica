// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          error_model.cpp
// Purpose:       How claimed uncertainties compare with errors actually
//                seen: from residuals whose truth is known, the factor the
//                claims must be multiplied by and the floor to add, so
//                that they describe the errors found.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "error_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace objectica {

namespace {

// The median absolute value of a normal error is this many standard
// deviations; dividing by it turns one into the other.
constexpr double k_median_abs = 0.6744897501960817;

// The middle value (the upper of the 2 middle ones when the count is
// even); 0 for an empty list. Takes a copy, which it reorders.
double
median_of(std::vector<double> values)
{
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + middle, values.end());
    return values[middle];
}

struct Entry {
    double residual = 0.0;
    double claimed = 0.0;
};

// The spread of residual over uncertainty, from the median.
double
spread_ratio(const std::vector<Entry> &entries, double scale, double floor)
{
    std::vector<double> ratio;
    ratio.reserve(entries.size());
    for (const Entry &e : entries) {
        ratio.push_back(std::fabs(e.residual) /
            std::hypot(scale * e.claimed, floor));
    }
    return median_of(ratio) / k_median_abs;
}

}  // namespace

// The scaled claim and the floor, added in quadrature.
double
Error_model::apply(double claimed) const
{
    return std::hypot(scale * claimed, floor);
}

// Fits the factor and floor from residuals of known truth. With too few
// usable entries the model comes back unchecked, with the reason.
Error_model
fit_error_model(const std::vector<double> &residual,
    const std::vector<double> &claimed, const Error_model_options &options)
{
    Error_model out;
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < residual.size() && i < claimed.size(); ++i) {
        if (claimed[i] > 0.0 && std::isfinite(claimed[i]) &&
            std::isfinite(residual[i])) {
            entries.push_back({residual[i], claimed[i]});
        }
    }
    out.count = static_cast<int>(entries.size());
    if (out.count < std::max(options.min_count, 2)) {
        char buffer[120];
        std::snprintf(buffer, sizeof buffer, "only %d residuals with an "
            "uncertainty, and %d are needed", out.count,
            std::max(options.min_count, 2));
        out.reason = buffer;
        return out;
    }
    out.checked = true;
    out.ratio_before = spread_ratio(entries, 1.0, 0.0);

    double scale2 = out.ratio_before * out.ratio_before;
    double floor2 = 0.0;
    const int groups = std::min(options.groups,
        out.count / std::max(options.min_count, 2));
    if (out.count >= options.min_count_floor && groups >= 2) {
        // Groups of like claimed uncertainty. In each, the spread seen
        // squared should be scale^2 x claimed^2 + floor^2: a straight
        // line through the groups gives both.
        std::sort(entries.begin(), entries.end(),
            [](const Entry &a, const Entry &b) {
                return a.claimed < b.claimed;
            });
        double sw = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        double sxx = 0.0;
        double sxy = 0.0;
        for (int g = 0; g < groups; ++g) {
            const std::size_t from = entries.size() *
                static_cast<std::size_t>(g) /
                static_cast<std::size_t>(groups);
            const std::size_t to = entries.size() *
                static_cast<std::size_t>(g + 1) /
                static_cast<std::size_t>(groups);
            std::vector<double> absolute;
            std::vector<double> claim2;
            for (std::size_t i = from; i < to; ++i) {
                absolute.push_back(std::fabs(entries[i].residual));
                claim2.push_back(entries[i].claimed * entries[i].claimed);
            }
            const double seen = median_of(absolute) / k_median_abs;
            const double x = median_of(claim2);
            const double y = seen * seen;
            // A spread squared from n values is known to about its own
            // size times the square root of 2 over n.
            const double w = static_cast<double>(to - from) /
                std::max(y * y, 1.0e-300);
            sw += w;
            sx += w * x;
            sy += w * y;
            sxx += w * x * x;
            sxy += w * x * y;
        }
        const double det = sw * sxx - sx * sx;
        if (det > 0.0) {
            scale2 = (sw * sxy - sx * sy) / det;
            floor2 = (sxx * sy - sx * sxy) / det;
        }
        if (!(floor2 > 0.0) || !(det > 0.0)) {
            // No floor: a factor alone.
            floor2 = 0.0;
            scale2 = out.ratio_before * out.ratio_before;
        } else if (!(scale2 > 0.0)) {
            scale2 = 0.0;
        }
    }
    out.fitted_scale = std::sqrt(std::max(scale2, 0.0));
    out.scale = std::max(1.0, out.fitted_scale);
    out.floor = std::sqrt(std::max(floor2, 0.0));
    if (out.fitted_scale < 1.0 && floor2 > 0.0) {
        // The factor was held at 1, so the floor is found again with it
        // there, from the quarter of the entries with the smallest
        // claims, where a floor shows: the amount that brings their
        // spread of residual over uncertainty to 1, and nothing if it is
        // under 1 already. The entries are sorted by claim.
        const std::vector<Entry> smallest(entries.begin(),
            entries.begin() + static_cast<std::ptrdiff_t>(
            std::max<std::size_t>(entries.size() / 4, 1)));
        double low = 0.0;
        double high = 0.0;
        for (const Entry &e : smallest) {
            high = std::max(high, std::fabs(e.residual));
        }
        high /= k_median_abs;
        if (spread_ratio(smallest, 1.0, 1.0e-300) <= 1.0) {
            high = 0.0;
        }
        for (int i = 0; i < 60 && high > 0.0; ++i) {
            const double middle = 0.5 * (low + high);
            if (spread_ratio(smallest, 1.0, middle) > 1.0) {
                low = middle;
            } else {
                high = middle;
            }
        }
        out.floor = 0.5 * (low + high);
    }
    out.ratio_after = spread_ratio(entries, out.scale,
        std::max(out.floor, 1.0e-300));
    return out;
}

}  // namespace objectica
