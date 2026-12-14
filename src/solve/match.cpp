// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          match.cpp
// Purpose:       Finds the scale, rotation and shift that lay one list of
//                points on another, by comparing the triangles they form.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "match.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <unordered_map>

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;

// 2 sides this nearly equal leave it unsettled which corner is which.
constexpr double k_distinct_sides = 0.98;
// A triangle this thin has a shape that small errors change.
constexpr double k_thinnest = 0.15;

struct Triangle {
    double mid_ratio = 0.0;       // middle side over longest
    double short_ratio = 0.0;     // shortest side over longest
    double longest = 0.0;
    // Corners in a fixed order: opposite the longest side, the middle
    // one, the shortest.
    int corner[3] = {0, 0, 0};
    bool counterclockwise = false;
};

// Every triangle of the points whose longest side is from `min_side` to
// `max_side`, leaving out those with 2 sides nearly equal and those too
// thin. Corners are ordered by the length of the side opposite each.
std::vector<Triangle>
build_triangles(const std::vector<Match_point> &points, double min_side,
    double max_side)
{
    std::vector<Triangle> out;
    const int n = static_cast<int>(points.size());
    std::vector<double> dist(static_cast<std::size_t>(n) *
        static_cast<std::size_t>(n), 0.0);
    const auto d = [&](int i, int j) -> double & {
        return dist[static_cast<std::size_t>(i) *
            static_cast<std::size_t>(n) + static_cast<std::size_t>(j)];
    };
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const double r = std::hypot(points[j].x - points[i].x,
                points[j].y - points[i].y);
            d(i, j) = r;
            d(j, i) = r;
        }
    }
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (d(i, j) > max_side) {
                continue;
            }
            for (int k = j + 1; k < n; ++k) {
                // Each side with the corner opposite it, longest first.
                double side[3] = {d(j, k), d(i, k), d(i, j)};
                int corner[3] = {i, j, k};
                if (side[0] > max_side || side[1] > max_side) {
                    continue;
                }
                for (int a = 0; a < 2; ++a) {
                    for (int b = a + 1; b < 3; ++b) {
                        if (side[b] > side[a]) {
                            std::swap(side[a], side[b]);
                            std::swap(corner[a], corner[b]);
                        }
                    }
                }
                if (side[0] < min_side || !(side[0] > 0.0)) {
                    continue;
                }
                Triangle t;
                t.longest = side[0];
                t.mid_ratio = side[1] / side[0];
                t.short_ratio = side[2] / side[0];
                if (t.mid_ratio > k_distinct_sides ||
                    side[2] > k_distinct_sides * side[1] ||
                    t.short_ratio < k_thinnest) {
                    continue;
                }
                for (int c = 0; c < 3; ++c) {
                    t.corner[c] = corner[c];
                }
                const Match_point &p0 = points[corner[0]];
                const Match_point &p1 = points[corner[1]];
                const Match_point &p2 = points[corner[2]];
                t.counterclockwise = (p1.x - p0.x) * (p2.y - p0.y) -
                    (p1.y - p0.y) * (p2.x - p0.x) > 0.0;
                out.push_back(t);
            }
        }
    }
    return out;
}

// One triangle pair's transformation: second = turn * first + shift, with
// the first list's y negated when flipped.
struct Vote {
    std::complex<double> turn;
    std::complex<double> shift;
    bool flipped = false;
};

struct Bin {
    int count = 0;
    std::complex<double> turn;
    std::complex<double> shift;
};

// The size of the angle between 2 directions in degrees, 0 to 180.
double
angle_between_deg(double a, double b)
{
    double d = std::fmod(a - b, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d < -180.0) {
        d += 360.0;
    }
    return std::fabs(d);
}

}  // namespace

// Pairs triangles of like shape, takes each pair's transformation as a
// vote, bins the votes by turn and shift, and returns the bins with the
// most. No candidates when a list has fewer than 3 points or the options'
// scale range, side range or tolerance is not usable.
Match_result
match_triangles(const std::vector<Match_point> &first,
    const std::vector<Match_point> &second, const Match_options &options)
{
    Match_result result;
    if (first.size() < 3 || second.size() < 3 ||
        !(options.scale_low > 0.0) ||
        !(options.scale_high >= options.scale_low) ||
        !(options.max_side > options.min_side) ||
        !(options.ratio_tolerance > 0.0)) {
        return result;
    }
    const double tol = options.ratio_tolerance;
    const std::vector<Triangle> tri_first = build_triangles(first,
        options.min_side / options.scale_high,
        options.max_side / options.scale_low);
    std::vector<Triangle> tri_second = build_triangles(second,
        options.min_side, options.max_side);
    std::sort(tri_second.begin(), tri_second.end(),
        [](const Triangle &a, const Triangle &b) {
            return a.mid_ratio < b.mid_ratio;
        });
    result.triangles_first = static_cast<long>(tri_first.size());
    result.triangles_second = static_cast<long>(tri_second.size());

    std::vector<Vote> votes;
    for (const Triangle &t : tri_first) {
        Triangle probe;
        probe.mid_ratio = t.mid_ratio - tol;
        auto it = std::lower_bound(tri_second.begin(), tri_second.end(),
            probe, [](const Triangle &a, const Triangle &b) {
                return a.mid_ratio < b.mid_ratio;
            });
        for (; it != tri_second.end() && it->mid_ratio <= t.mid_ratio + tol;
            ++it) {
            if (std::fabs(it->short_ratio - t.short_ratio) > tol) {
                continue;
            }
            const double scale = it->longest / t.longest;
            if (scale < options.scale_low || scale > options.scale_high) {
                continue;
            }
            Vote vote;
            vote.flipped = it->counterclockwise != t.counterclockwise;
            if (options.flipped && *options.flipped != vote.flipped) {
                continue;
            }
            // Least squares over the 3 corners, in complex numbers.
            std::complex<double> p[3];
            std::complex<double> q[3];
            std::complex<double> p_mean;
            std::complex<double> q_mean;
            for (int c = 0; c < 3; ++c) {
                const Match_point &a = first[t.corner[c]];
                const Match_point &b = second[it->corner[c]];
                p[c] = {a.x, vote.flipped ? -a.y : a.y};
                q[c] = {b.x, b.y};
                p_mean += p[c] / 3.0;
                q_mean += q[c] / 3.0;
            }
            std::complex<double> top;
            double bottom = 0.0;
            for (int c = 0; c < 3; ++c) {
                top += (q[c] - q_mean) * std::conj(p[c] - p_mean);
                bottom += std::norm(p[c] - p_mean);
            }
            vote.turn = top / bottom;
            vote.shift = q_mean - vote.turn * p_mean;
            votes.push_back(vote);
        }
    }
    result.pairs = static_cast<long>(votes.size());
    if (votes.empty()) {
        return result;
    }

    // Bins 4 tolerances wide. A pair's turn is off by about the tolerance,
    // and its shift by that times how far the triangle is from the middle.
    // Every vote goes into 2 grids half a bin apart in each of the 3
    // numbers, so a cluster is whole in at least 1 bin.
    double extent = 0.0;
    for (const Match_point &p : first) {
        extent = std::max(extent, std::hypot(p.x, p.y));
    }
    const double angle_bin = 4.0 * tol * 180.0 / k_pi;
    const double shift_bin =
        std::max(4.0 * tol * extent * options.scale_high, 1.0e-12);
    const long angle_bins =
        std::max(1L, std::lround(360.0 / angle_bin));
    std::unordered_map<std::uint64_t, Bin> bins;
    bins.reserve(votes.size() * 8);
    for (const Vote &v : votes) {
        const double angle = std::arg(v.turn) * 180.0 / k_pi + 180.0;
        for (int grid = 0; grid < 8; ++grid) {
            const double oa = (grid & 1) != 0 ? 0.5 : 0.0;
            const double ox = (grid & 2) != 0 ? 0.5 : 0.0;
            const double oy = (grid & 4) != 0 ? 0.5 : 0.0;
            long ia = static_cast<long>(std::floor(angle / angle_bin + oa)) %
                angle_bins;
            if (ia < 0) {
                ia += angle_bins;
            }
            const long ix = static_cast<long>(
                std::floor(v.shift.real() / shift_bin + ox));
            const long iy = static_cast<long>(
                std::floor(v.shift.imag() / shift_bin + oy));
            const std::uint64_t key =
                (static_cast<std::uint64_t>(grid) << 60) |
                (static_cast<std::uint64_t>(v.flipped ? 1 : 0) << 59) |
                ((static_cast<std::uint64_t>(ia) & 0xfffffULL) << 38) |
                ((static_cast<std::uint64_t>(ix) & 0x7ffffULL) << 19) |
                (static_cast<std::uint64_t>(iy) & 0x7ffffULL);
            Bin &bin = bins[key];
            bin.count += 1;
            bin.turn += v.turn;
            bin.shift += v.shift;
        }
    }
    struct Peak {
        int count = 0;
        std::uint64_t key = 0;
        const Bin *bin = nullptr;
    };
    std::vector<Peak> peaks;
    peaks.reserve(bins.size());
    for (const auto &entry : bins) {
        if (entry.second.count >= 2) {
            peaks.push_back({entry.second.count, entry.first,
                &entry.second});
        }
    }
    // The key settles ties, so the order does not depend on the hash.
    std::sort(peaks.begin(), peaks.end(), [](const Peak &a, const Peak &b) {
        return a.count != b.count ? a.count > b.count : a.key < b.key;
    });

    // A cluster shows up in several bins, so more peaks are looked at than
    // candidates wanted, but not all of them.
    int examined = 0;
    for (const Peak &peak : peaks) {
        if (static_cast<int>(result.candidates.size()) >=
            options.candidates || ++examined > 16 * options.candidates) {
            break;
        }
        const bool flipped = ((peak.key >> 59) & 1ULL) != 0;
        std::complex<double> turn =
            peak.bin->turn / static_cast<double>(peak.count);
        std::complex<double> shift =
            peak.bin->shift / static_cast<double>(peak.count);
        // Every vote near the bin's mean, then once more about their mean.
        int count = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const double angle = std::arg(turn) * 180.0 / k_pi;
            std::complex<double> turn_sum;
            std::complex<double> shift_sum;
            count = 0;
            for (const Vote &v : votes) {
                if (v.flipped != flipped || angle_between_deg(
                        std::arg(v.turn) * 180.0 / k_pi, angle) >
                        0.5 * angle_bin ||
                    std::fabs(v.shift.real() - shift.real()) >
                        0.5 * shift_bin ||
                    std::fabs(v.shift.imag() - shift.imag()) >
                        0.5 * shift_bin) {
                    continue;
                }
                turn_sum += v.turn;
                shift_sum += v.shift;
                ++count;
            }
            if (count == 0) {
                break;
            }
            turn = turn_sum / static_cast<double>(count);
            shift = shift_sum / static_cast<double>(count);
        }
        if (count < 2) {
            continue;
        }
        Similarity s;
        s.scale = std::abs(turn);
        s.rotation_deg = std::arg(turn) * 180.0 / k_pi;
        s.flipped = flipped;
        s.tx = shift.real();
        s.ty = shift.imag();
        s.votes = count;
        bool repeat = false;
        for (const Similarity &kept : result.candidates) {
            if (kept.flipped == s.flipped && angle_between_deg(
                    kept.rotation_deg, s.rotation_deg) < angle_bin &&
                std::fabs(kept.tx - s.tx) < shift_bin &&
                std::fabs(kept.ty - s.ty) < shift_bin) {
                repeat = true;
                break;
            }
        }
        if (!repeat) {
            result.candidates.push_back(s);
        }
    }
    std::stable_sort(result.candidates.begin(), result.candidates.end(),
        [](const Similarity &a, const Similarity &b) {
            return a.votes > b.votes;
        });
    return result;
}

}  // namespace objectica
