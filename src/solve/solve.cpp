// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve.cpp
// Purpose:       The plate solution of a frame: its measured sources matched
//                to reference stars, and the linear fit between them.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "solve.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "match.hpp"
#include "small_solve.hpp"

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
// For errors alike in both coordinates, the median distance from the truth
// is this many times the standard deviation of 1 coordinate.
constexpr double k_median_distance = 1.17741;

constexpr std::uint16_t k_unfit_source = k_src_edge | k_src_saturated |
    k_src_blended | k_src_not_measured | k_src_trailed | k_src_shape_differs;
constexpr std::uint16_t k_unfit_star = k_ref_no_proper_motion |
    k_ref_duplicated | k_ref_poor_fit;

struct Pair {
    int source = 0;
    int star = 0;
    double distance = 0.0;      // arcseconds
};

bool
has_position(const Source &s)
{
    return (s.flags & k_src_not_measured) == 0 && std::isfinite(s.x) &&
        std::isfinite(s.y);
}

bool
fit_worthy(const Source &s, const Reference_star &star)
{
    return (s.flags & k_unfit_source) == 0 &&
        (star.flags & k_unfit_star) == 0 && std::isfinite(s.sigma_x) &&
        std::isfinite(s.sigma_y) && s.sigma_x > 0.0 && s.sigma_y > 0.0;
}

// The uncertainty of a source's place in 1 coordinate, arcseconds; 0 when
// its fit gave none.
double
source_sigma(const Source &s, double scale_arcsec)
{
    const double variance =
        0.5 * (s.sigma_x * s.sigma_x + s.sigma_y * s.sigma_y);
    if (!std::isfinite(variance) || variance < 0.0) {
        return 0.0;
    }
    return scale_arcsec * std::sqrt(variance);
}

// How far from its star a source may lie and still be matched.
double
radius_for(const Source &s, double scale_arcsec, double unexplained,
    const Solve_options &options, double widest)
{
    return std::min(widest, std::max(options.min_radius_arcsec,
        options.clip * std::hypot(source_sigma(s, scale_arcsec),
        unexplained)));
}

double
difference_deg(double a, double b)
{
    double d = std::fmod(a - b, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d < -180.0) {
        d += 360.0;
    }
    return d;
}

// Where each star falls on the tangent plane of the solution, arcseconds.
// A star with no image there gets not-a-number.
std::vector<Match_point>
project_stars(const Linear_wcs &wcs, const std::vector<Reference_star> &stars)
{
    std::vector<Match_point> plane(stars.size());
    for (std::size_t i = 0; i < stars.size(); ++i) {
        double xi = 0.0;
        double eta = 0.0;
        if (tan_project(wcs.crval_ra, wcs.crval_dec, stars[i].ra_deg,
                stars[i].dec_deg, xi, eta)) {
            plane[i] = {xi * 3600.0, eta * 3600.0};
        } else {
            plane[i] = {std::nan(""), std::nan("")};
        }
    }
    return plane;
}

Match_point
source_on_plane(const Linear_wcs &wcs, const Source &s)
{
    const double u = s.x - wcs.crpix_x;
    const double v = s.y - wcs.crpix_y;
    return {(wcs.cd11 * u + wcs.cd12 * v) * 3600.0,
        (wcs.cd21 * u + wcs.cd22 * v) * 3600.0};
}

// Each source with the nearest star within its radius. A star that 2
// sources claim goes to the nearer, and the other source goes unmatched.
std::vector<Pair>
match_pairs(const Linear_wcs &wcs, const std::vector<Source> &sources,
    const std::vector<int> &source_set, const std::vector<double> &radii,
    const std::vector<Match_point> &plane, const std::vector<int> &star_set)
{
    std::vector<int> by_xi;
    by_xi.reserve(star_set.size());
    for (int i : star_set) {
        if (std::isfinite(plane[static_cast<std::size_t>(i)].x)) {
            by_xi.push_back(i);
        }
    }
    std::sort(by_xi.begin(), by_xi.end(), [&](int a, int b) {
        return plane[static_cast<std::size_t>(a)].x <
            plane[static_cast<std::size_t>(b)].x;
    });
    // For each star, the place of its best pair so far in `pairs`.
    std::vector<int> holder(plane.size(), -1);
    std::vector<Pair> pairs;
    for (int si : source_set) {
        const double radius = radii[static_cast<std::size_t>(si)];
        const Match_point at =
            source_on_plane(wcs, sources[static_cast<std::size_t>(si)]);
        auto it = std::lower_bound(by_xi.begin(), by_xi.end(),
            at.x - radius, [&](int a, double value) {
                return plane[static_cast<std::size_t>(a)].x < value;
            });
        int best = -1;
        double best_distance = radius;
        for (; it != by_xi.end() &&
            plane[static_cast<std::size_t>(*it)].x <= at.x + radius; ++it) {
            const Match_point &p = plane[static_cast<std::size_t>(*it)];
            const double distance = std::hypot(p.x - at.x, p.y - at.y);
            if (distance <= best_distance) {
                best_distance = distance;
                best = *it;
            }
        }
        if (best < 0) {
            continue;
        }
        const int held = holder[static_cast<std::size_t>(best)];
        if (held < 0) {
            holder[static_cast<std::size_t>(best)] =
                static_cast<int>(pairs.size());
            pairs.push_back({si, best, best_distance});
        } else if (best_distance <
            pairs[static_cast<std::size_t>(held)].distance) {
            pairs[static_cast<std::size_t>(held)] = {si, best,
                best_distance};
        }
    }
    return pairs;
}

// The expected error of a pair in 1 coordinate from the measurement and
// the catalog alone, arcseconds.
double
pair_sigma(const Source &s, const Reference_star &star, double scale_arcsec)
{
    const double catalog = 0.5e-6 *
        (star.sigma_ra_mas * star.sigma_ra_mas +
        star.sigma_dec_mas * star.sigma_dec_mas);
    const double measured = source_sigma(s, scale_arcsec);
    return std::sqrt(measured * measured +
        (std::isfinite(catalog) ? catalog : 0.0));
}

// The scatter that, added in quadrature to each pair's expected error,
// makes the residuals as large as they are: the value for which the median
// of distance over total error is what errors of that size would give.
// 0 when the expected errors alone already account for them.
double
unexplained_scatter(const std::vector<double> &distance,
    const std::vector<double> &sigma)
{
    const auto median_ratio = [&](double extra) {
        std::vector<double> ratio(distance.size());
        for (std::size_t i = 0; i < distance.size(); ++i) {
            ratio[i] = distance[i] / std::hypot(sigma[i], extra);
        }
        std::nth_element(ratio.begin(), ratio.begin() + ratio.size() / 2,
            ratio.end());
        return ratio[ratio.size() / 2];
    };
    double high = 0.0;
    for (double d : distance) {
        high = std::max(high, d);
    }
    if (distance.empty() || !(high > 0.0) ||
        median_ratio(1.0e-9) <= k_median_distance) {
        return 0.0;
    }
    double low = 0.0;
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        if (median_ratio(middle) > k_median_distance) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return 0.5 * (low + high);
}

// The weighted linear fit of the pairs, about the frame's middle. The
// tangent point is moved until it is the image of the middle pixel, so the
// fit has no constant term left. False when the fit cannot be made.
bool
fit_linear(Linear_wcs &wcs, const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars,
    const std::vector<Pair> &fit_set, double scale_arcsec,
    double unexplained)
{
    // Pixel offsets in thousands, to keep the sums of like size.
    constexpr double k_unit = 1000.0;
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<double> normal(9, 0.0);
        std::vector<double> rhs_xi(3, 0.0);
        std::vector<double> rhs_eta(3, 0.0);
        for (const Pair &pair : fit_set) {
            const Source &s = sources[static_cast<std::size_t>(pair.source)];
            const Reference_star &star =
                stars[static_cast<std::size_t>(pair.star)];
            double xi = 0.0;
            double eta = 0.0;
            if (!tan_project(wcs.crval_ra, wcs.crval_dec, star.ra_deg,
                    star.dec_deg, xi, eta)) {
                continue;
            }
            const double sigma = pair_sigma(s, star, scale_arcsec);
            const double weight =
                1.0 / (sigma * sigma + unexplained * unexplained);
            const double basis[3] = {1.0, (s.x - wcs.crpix_x) / k_unit,
                (s.y - wcs.crpix_y) / k_unit};
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) {
                    normal[static_cast<std::size_t>(a * 3 + b)] +=
                        weight * basis[a] * basis[b];
                }
                rhs_xi[static_cast<std::size_t>(a)] +=
                    weight * basis[a] * xi * 3600.0;
                rhs_eta[static_cast<std::size_t>(a)] +=
                    weight * basis[a] * eta * 3600.0;
            }
        }
        if (!cholesky_factor(normal, 3)) {
            return false;
        }
        cholesky_solve(normal, 3, rhs_xi);
        cholesky_solve(normal, 3, rhs_eta);
        wcs.cd11 = rhs_xi[1] / k_unit / 3600.0;
        wcs.cd12 = rhs_xi[2] / k_unit / 3600.0;
        wcs.cd21 = rhs_eta[1] / k_unit / 3600.0;
        wcs.cd22 = rhs_eta[2] / k_unit / 3600.0;
        double ra = 0.0;
        double dec = 0.0;
        tan_deproject(wcs.crval_ra, wcs.crval_dec, rhs_xi[0] / 3600.0,
            rhs_eta[0] / 3600.0, ra, dec);
        wcs.crval_ra = ra;
        wcs.crval_dec = dec;
        if (std::hypot(rhs_xi[0], rhs_eta[0]) < 1.0e-7) {
            break;
        }
    }
    return std::isfinite(wcs.cd11) && std::isfinite(wcs.cd12) &&
        std::isfinite(wcs.cd21) && std::isfinite(wcs.cd22) &&
        wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21 != 0.0;
}

Star_residual
residual_of(const Linear_wcs &wcs, const Source &s,
    const Reference_star &star, const Pair &pair)
{
    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(wcs, s.x, s.y, ra, dec);
    Star_residual r;
    r.source = pair.source;
    r.star = pair.star;
    r.d_ra_arcsec = difference_deg(ra, star.ra_deg) * 3600.0 *
        std::cos(star.dec_deg * k_pi / 180.0);
    r.d_dec_arcsec = (dec - star.dec_deg) * 3600.0;
    return r;
}

std::string
text(const char *format, double a, double b = 0.0)
{
    char buffer[200];
    std::snprintf(buffer, sizeof buffer, format, a, b);
    return buffer;
}

}  // namespace

Plate_solution
solve_plate(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, int width, int height,
    const Solve_hint &hint, const Solve_options &options)
{
    Plate_solution out;
    out.hint_source = hint.source;
    if (!(hint.scale_arcsec > 0.0) || width <= 0 || height <= 0) {
        out.reason = "the pixel scale is not known";
        return out;
    }

    // Sources by brightness: those with a position, and of those the ones
    // clear of the edge, which the triangles and the first test use.
    std::vector<int> positioned;
    std::vector<int> bright;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        if (!has_position(sources[i])) {
            continue;
        }
        positioned.push_back(static_cast<int>(i));
        if ((sources[i].flags & k_src_edge) == 0 && sources[i].flux > 0.0) {
            bright.push_back(static_cast<int>(i));
        }
    }
    std::stable_sort(bright.begin(), bright.end(), [&](int a, int b) {
        return sources[static_cast<std::size_t>(a)].flux >
            sources[static_cast<std::size_t>(b)].flux;
    });

    // Stars by brightness, with those that have no magnitude last.
    std::vector<int> all_stars(stars.size());
    for (std::size_t i = 0; i < stars.size(); ++i) {
        all_stars[i] = static_cast<int>(i);
    }
    std::stable_sort(all_stars.begin(), all_stars.end(), [&](int a, int b) {
        const double ga = stars[static_cast<std::size_t>(a)].g_mag;
        const double gb = stars[static_cast<std::size_t>(b)].g_mag;
        if (std::isnan(ga) || std::isnan(gb)) {
            return !std::isnan(ga) && std::isnan(gb);
        }
        return ga < gb;
    });

    const int needed = std::max(options.min_matches, 3);
    if (static_cast<int>(bright.size()) < needed) {
        out.reason = text("only %.0f usable sources, and %.0f are needed",
            static_cast<double>(bright.size()), needed);
        return out;
    }
    if (static_cast<int>(stars.size()) < needed) {
        out.reason = text("only %.0f catalog stars, and %.0f are needed",
            static_cast<double>(stars.size()), needed);
        return out;
    }

    // The area the stars cover against the frame's, to make the 2 bright
    // lists reach about equally deep.
    double reach_deg = 0.0;
    for (const Reference_star &star : stars) {
        reach_deg = std::max(reach_deg, angular_separation_deg(hint.ra_deg,
            hint.dec_deg, star.ra_deg, star.dec_deg));
    }
    const double covered_arcsec2 =
        k_pi * reach_deg * reach_deg * 3600.0 * 3600.0;
    const double frame_arcsec2 = static_cast<double>(width) *
        static_cast<double>(height) * hint.scale_arcsec * hint.scale_arcsec;
    const double area_ratio = std::max(1.0, covered_arcsec2 / frame_arcsec2);
    const auto star_share = [&](int source_count, int most) {
        const double wanted = std::ceil(static_cast<double>(source_count) *
            options.catalog_factor * area_ratio);
        const double limit = static_cast<double>(
            std::min<std::size_t>(stars.size(),
            static_cast<std::size_t>(most)));
        return static_cast<int>(std::min(wanted, limit));
    };

    Linear_wcs start;
    start.crval_ra = hint.ra_deg;
    start.crval_dec = hint.dec_deg;
    start.crpix_x = 0.5 * (width - 1);
    start.crpix_y = 0.5 * (height - 1);
    const std::vector<Match_point> hint_plane = project_stars(start, stars);

    // Triangles.
    const int n_tri = std::min<int>(options.bright_sources,
        static_cast<int>(bright.size()));
    const int m_tri = std::max(star_share(n_tri, options.catalog_most),
        std::min<int>(n_tri, static_cast<int>(stars.size())));
    std::vector<Match_point> first;
    for (int i = 0; i < n_tri; ++i) {
        const Source &s = sources[static_cast<std::size_t>(bright[
            static_cast<std::size_t>(i)])];
        first.push_back({s.x - start.crpix_x, s.y - start.crpix_y});
    }
    std::vector<Match_point> second;
    for (int i : all_stars) {
        if (static_cast<int>(second.size()) >= m_tri) {
            break;
        }
        if (std::isfinite(hint_plane[static_cast<std::size_t>(i)].x)) {
            second.push_back(hint_plane[static_cast<std::size_t>(i)]);
        }
    }
    const double short_side =
        std::min(width, height) * hint.scale_arcsec;
    Match_options match_options;
    match_options.scale_low =
        hint.scale_arcsec * (1.0 - hint.scale_tolerance);
    match_options.scale_high =
        hint.scale_arcsec * (1.0 + hint.scale_tolerance);
    match_options.ratio_tolerance = options.ratio_tolerance;
    match_options.min_side = 0.05 * short_side;
    match_options.max_side = 0.6 * short_side;
    if (hint.mirrored) {
        match_options.flipped = !*hint.mirrored;
    }
    // More than are tried, since a known rotation may rule some out.
    match_options.candidates = 6;
    const Match_result matched =
        match_triangles(first, second, match_options);
    out.sources_in_triangles = n_tri;
    out.stars_in_triangles = static_cast<int>(second.size());
    out.triangle_pairs = matched.pairs;

    std::vector<Similarity> candidates;
    for (const Similarity &c : matched.candidates) {
        // The direction of the frame's y axis under this transformation.
        const double sign = c.flipped ? -1.0 : 1.0;
        const double turn = c.rotation_deg * k_pi / 180.0;
        const double rotation = std::atan2(-sign * std::sin(turn),
            sign * std::cos(turn)) * 180.0 / k_pi;
        if (hint.rotation_deg && std::fabs(difference_deg(rotation,
                *hint.rotation_deg)) > hint.rotation_tolerance_deg) {
            continue;
        }
        if (candidates.size() < 3) {
            candidates.push_back(c);
        }
    }
    if (candidates.empty()) {
        out.reason = text("no transformation found: %.0f triangle pairs "
            "agreed in shape, and no 2 of them on where the frame is",
            static_cast<double>(matched.pairs));
        return out;
    }

    const double half_diagonal = 0.5 * std::hypot(width, height);
    const double first_radius = 2.0 * options.ratio_tolerance *
        half_diagonal * hint.scale_arcsec;
    const int n_verify = std::min<int>(options.verify_sources,
        static_cast<int>(bright.size()));
    const std::vector<int> verify_sources(bright.begin(),
        bright.begin() + n_verify);
    const std::vector<int> verify_stars(all_stars.begin(),
        all_stars.begin() + std::max(star_share(n_verify,
        static_cast<int>(stars.size())),
        std::min<int>(n_verify, static_cast<int>(stars.size()))));

    std::string best_failure;
    for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
        const Similarity &c = candidates[ci];
        out.candidates_tried = static_cast<int>(ci) + 1;
        // The transformation as a starting solution.
        Linear_wcs wcs = start;
        const double sign = c.flipped ? -1.0 : 1.0;
        const double turn = c.rotation_deg * k_pi / 180.0;
        wcs.cd11 = c.scale * std::cos(turn) / 3600.0;
        wcs.cd12 = -sign * c.scale * std::sin(turn) / 3600.0;
        wcs.cd21 = c.scale * std::sin(turn) / 3600.0;
        wcs.cd22 = sign * c.scale * std::cos(turn) / 3600.0;
        tan_deproject(hint.ra_deg, hint.dec_deg, c.tx / 3600.0,
            c.ty / 3600.0, wcs.crval_ra, wcs.crval_dec);

        // In the first round every source has the wide radius the
        // triangles' accuracy calls for; afterward each has its own.
        std::vector<double> radii(sources.size(), first_radius);
        double unexplained = options.floor_arcsec;
        std::vector<Pair> pairs;
        std::vector<Pair> fit_set;
        std::vector<Pair> last_fit_set;
        std::string failure;
        bool settled = false;
        int rounds = 0;
        for (int round = 0; round < options.max_rounds; ++round) {
            const std::vector<Match_point> plane = project_stars(wcs, stars);
            pairs = match_pairs(wcs, sources,
                round == 0 ? verify_sources : positioned, radii, plane,
                round == 0 ? verify_stars : all_stars);
            fit_set.clear();
            for (const Pair &pair : pairs) {
                if (fit_worthy(
                        sources[static_cast<std::size_t>(pair.source)],
                        stars[static_cast<std::size_t>(pair.star)])) {
                    fit_set.push_back(pair);
                }
            }
            rounds = round + 1;
            if (static_cast<int>(fit_set.size()) < needed) {
                failure = text("%.0f sources fell on a catalog star, but "
                    "only %.0f of them clean (not saturated, blended, "
                    "trailed or at the edge, on a star the catalog does "
                    "not doubt), too few to fit",
                    static_cast<double>(pairs.size()),
                    static_cast<double>(fit_set.size()));
                break;
            }
            const bool same = round > 0 &&
                fit_set.size() == last_fit_set.size() &&
                std::equal(fit_set.begin(), fit_set.end(),
                last_fit_set.begin(), [](const Pair &a, const Pair &b) {
                    return a.source == b.source && a.star == b.star;
                });
            if (same || settled) {
                break;
            }
            const Linear_wcs before = wcs;
            if (!fit_linear(wcs, sources, stars, fit_set,
                    hint.scale_arcsec, unexplained)) {
                failure = "the linear fit could not be made";
                break;
            }
            last_fit_set = fit_set;
            // A few stars at the edge of their radius can go in and out
            // forever; once no corner moves by a thousandth of an
            // arcsecond the solution is settled, and the next matching is
            // the last.
            double moved = 0.0;
            for (int corner = 0; corner < 4; ++corner) {
                const double x = (corner & 1) != 0 ? width - 1.0 : 0.0;
                const double y = (corner & 2) != 0 ? height - 1.0 : 0.0;
                double ra_before = 0.0;
                double dec_before = 0.0;
                double ra_after = 0.0;
                double dec_after = 0.0;
                pixel_to_sky(before, x, y, ra_before, dec_before);
                pixel_to_sky(wcs, x, y, ra_after, dec_after);
                moved = std::max(moved, 3600.0 * angular_separation_deg(
                    ra_before, dec_before, ra_after, dec_after));
            }
            settled = round > 0 && moved < 1.0e-3;
            // What the stars just fitted leave unexplained sets the
            // weights and the radii of the next round.
            std::vector<double> distance;
            std::vector<double> sigma;
            distance.reserve(fit_set.size());
            sigma.reserve(fit_set.size());
            for (const Pair &pair : fit_set) {
                const Source &s =
                    sources[static_cast<std::size_t>(pair.source)];
                const Reference_star &star =
                    stars[static_cast<std::size_t>(pair.star)];
                const Star_residual r = residual_of(wcs, s, star, pair);
                distance.push_back(
                    std::hypot(r.d_ra_arcsec, r.d_dec_arcsec));
                sigma.push_back(pair_sigma(s, star, hint.scale_arcsec));
            }
            unexplained = std::max(options.floor_arcsec,
                unexplained_scatter(distance, sigma));
            for (int si : positioned) {
                radii[static_cast<std::size_t>(si)] = radius_for(
                    sources[static_cast<std::size_t>(si)],
                    hint.scale_arcsec, unexplained, options, first_radius);
            }
        }

        // Confirmed only if far more sources land on a star than chance
        // would put there.
        double chance = 0.0;
        if (failure.empty()) {
            for (int si : positioned) {
                const double radius = radii[static_cast<std::size_t>(si)];
                chance += static_cast<double>(stars.size()) /
                    covered_arcsec2 * k_pi * radius * radius;
            }
            const double wanted = std::max<double>(needed,
                options.chance_factor * chance);
            if (static_cast<double>(pairs.size()) < wanted) {
                failure = text("%.0f sources fell on a catalog star, where "
                    "%.0f were needed to rule out chance",
                    static_cast<double>(pairs.size()), std::ceil(wanted));
            }
        }
        if (!failure.empty()) {
            if (best_failure.empty()) {
                best_failure = failure;
            }
            continue;
        }

        out.solved = true;
        out.wcs = wcs;
        out.scale_arcsec = wcs_scale_arcsec(wcs);
        out.rotation_deg = wcs_rotation_deg(wcs);
        out.mirrored = wcs_mirrored(wcs);
        out.unexplained_arcsec = unexplained;
        out.match_radius_arcsec = std::min(first_radius,
            std::max(options.min_radius_arcsec, options.clip * unexplained));
        out.chance_matches = chance;
        out.rounds = rounds;
        out.votes = c.votes;
        for (std::size_t other = 0; other < candidates.size(); ++other) {
            if (other != ci) {
                out.votes_next =
                    std::max(out.votes_next, candidates[other].votes);
            }
        }
        out.hint_offset_arcsec = 3600.0 * angular_separation_deg(
            hint.ra_deg, hint.dec_deg, wcs.crval_ra, wcs.crval_dec);
        double sum_ra = 0.0;
        double sum_dec = 0.0;
        for (const Pair &pair : pairs) {
            const Source &s = sources[static_cast<std::size_t>(pair.source)];
            const Reference_star &star =
                stars[static_cast<std::size_t>(pair.star)];
            Star_residual r = residual_of(wcs, s, star, pair);
            r.used = fit_worthy(s, star);
            if (r.used) {
                sum_ra += r.d_ra_arcsec * r.d_ra_arcsec;
                sum_dec += r.d_dec_arcsec * r.d_dec_arcsec;
                out.stars_used += 1;
            }
            out.residuals.push_back(r);
        }
        out.stars_matched = static_cast<int>(pairs.size());
        out.rms_ra = std::sqrt(sum_ra / out.stars_used);
        out.rms_dec = std::sqrt(sum_dec / out.stars_used);
        return out;
    }
    out.reason = "no transformation was confirmed; the best: " +
        best_failure;
    return out;
}

}  // namespace objectica
