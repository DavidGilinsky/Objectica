// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve.cpp
// Purpose:       The plate solution of a frame: its measured sources matched
//                to reference stars, and the fit between them, linear with
//                polynomial distortion as far as the stars show it.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.3.0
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

// True for a source that was measured and has a finite position.
bool
has_position(const Source &s)
{
    return (s.flags & k_src_not_measured) == 0 && std::isfinite(s.x) &&
        std::isfinite(s.y);
}

// True for a pair the fit may use: neither the source nor the star carries
// a flag that rules it out, and the source has position uncertainties
// above 0.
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

// a - b for 2 angles in degrees, brought into -180 to 180.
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
project_stars(const Sky_wcs &sky, const std::vector<Reference_star> &stars)
{
    const Linear_wcs &wcs = sky.linear;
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

// Where a source falls on the solution's tangent plane, arcseconds, with
// the distortion applied.
Match_point
source_on_plane(const Sky_wcs &sky, const Source &s)
{
    const Linear_wcs &wcs = sky.linear;
    double u = 0.0;
    double v = 0.0;
    sip_forward(sky, s.x - wcs.crpix_x, s.y - wcs.crpix_y, u, v);
    return {(wcs.cd11 * u + wcs.cd12 * v) * 3600.0,
        (wcs.cd21 * u + wcs.cd22 * v) * 3600.0};
}

// Each source with the nearest star within its radius. A star that 2
// sources claim goes to the nearer, and the other source goes unmatched.
std::vector<Pair>
match_pairs(const Sky_wcs &wcs, const std::vector<Source> &sources,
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

// The weighted fit of the pairs: on the tangent plane, each coordinate as
// a polynomial of this order in the pixel offsets from the frame's middle.
// Order 1 is the linear solution. The tangent point is moved until it is
// the image of the middle pixel, so the fit has no constant term left; the
// linear terms become the matrix and the rest the distortion. `covariance`
// gets the inverse of the normal matrix, for offsets in units of `unit`,
// and `chi2` the weighted sum of the squared residuals left. False when
// the fit cannot be made.
bool
fit_plate(Sky_wcs &sky, int order, const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars,
    const std::vector<Pair> &fit_set, double scale_arcsec,
    double unexplained, double unit, std::vector<double> &covariance,
    double &chi2)
{
    const int n = poly_terms(order);
    Linear_wcs &wcs = sky.linear;
    std::vector<double> normal;
    std::vector<double> rhs_xi;
    std::vector<double> rhs_eta;
    for (int pass = 0; pass < 8; ++pass) {
        normal.assign(static_cast<std::size_t>(n * n), 0.0);
        rhs_xi.assign(static_cast<std::size_t>(n), 0.0);
        rhs_eta.assign(static_cast<std::size_t>(n), 0.0);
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
            double basis[21];
            poly_basis(order, (s.x - wcs.crpix_x) / unit,
                (s.y - wcs.crpix_y) / unit, basis);
            for (int a = 0; a < n; ++a) {
                for (int b = 0; b <= a; ++b) {
                    normal[static_cast<std::size_t>(a * n + b)] +=
                        weight * basis[a] * basis[b];
                }
                rhs_xi[static_cast<std::size_t>(a)] +=
                    weight * basis[a] * xi * 3600.0;
                rhs_eta[static_cast<std::size_t>(a)] +=
                    weight * basis[a] * eta * 3600.0;
            }
        }
        for (int a = 0; a < n; ++a) {
            for (int b = a + 1; b < n; ++b) {
                normal[static_cast<std::size_t>(a * n + b)] =
                    normal[static_cast<std::size_t>(b * n + a)];
            }
        }
        std::vector<double> factor = normal;
        if (!cholesky_factor(factor, n)) {
            return false;
        }
        cholesky_solve(factor, n, rhs_xi);
        cholesky_solve(factor, n, rhs_eta);
        wcs.cd11 = rhs_xi[1] / unit / 3600.0;
        wcs.cd12 = rhs_xi[2] / unit / 3600.0;
        wcs.cd21 = rhs_eta[1] / unit / 3600.0;
        wcs.cd22 = rhs_eta[2] / unit / 3600.0;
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
    const double det = wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21;
    if (!std::isfinite(det) || det == 0.0) {
        return false;
    }
    chi2 = 0.0;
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
        double basis[21];
        poly_basis(order, (s.x - wcs.crpix_x) / unit,
            (s.y - wcs.crpix_y) / unit, basis);
        // The constant term went into the tangent point.
        double left_xi = xi * 3600.0;
        double left_eta = eta * 3600.0;
        for (int k = 1; k < n; ++k) {
            left_xi -= rhs_xi[static_cast<std::size_t>(k)] * basis[k];
            left_eta -= rhs_eta[static_cast<std::size_t>(k)] * basis[k];
        }
        chi2 += (left_xi * left_xi + left_eta * left_eta) /
            (sigma * sigma + unexplained * unexplained);
    }
    // The terms past the linear ones, taken back through the matrix, are
    // the distortion in pixels.
    sky.order = order < 2 ? 0 : order;
    sky.a.fill(0.0);
    sky.b.fill(0.0);
    for (int d = 2; d <= order; ++d) {
        for (int q = 0; q <= d; ++q) {
            const std::size_t k =
                static_cast<std::size_t>(poly_index(d - q, q));
            const double per = std::pow(unit, d) * 3600.0;
            const double xi = rhs_xi[k] / per;
            const double eta = rhs_eta[k] / per;
            sky.a[k] = (wcs.cd22 * xi - wcs.cd12 * eta) / det;
            sky.b[k] = (wcs.cd11 * eta - wcs.cd21 * xi) / det;
        }
    }
    for (int k = 0; k < 21; ++k) {
        if (!std::isfinite(sky.a[static_cast<std::size_t>(k)]) ||
            !std::isfinite(sky.b[static_cast<std::size_t>(k)])) {
            return false;
        }
    }
    return invert_spd(normal, n, covariance);
}

// How many of the frame's 9 parts, 3 by 3, hold a star of the fit.
int
cells_covered(const std::vector<Source> &sources,
    const std::vector<Pair> &fit_set, int width, int height)
{
    bool seen[9] = {false, false, false, false, false, false, false, false,
        false};
    for (const Pair &pair : fit_set) {
        const Source &s = sources[static_cast<std::size_t>(pair.source)];
        const int cx = std::min(2, std::max(0,
            static_cast<int>(3.0 * s.x / width)));
        const int cy = std::min(2, std::max(0,
            static_cast<int>(3.0 * s.y / height)));
        seen[cy * 3 + cx] = true;
    }
    int count = 0;
    for (bool cell : seen) {
        count += cell ? 1 : 0;
    }
    return count;
}

// The lowest order from `lowest` to `highest` that fits these stars as
// well as every higher one, within what chance makes of the difference.
// Fitting more terms always leaves less: with nothing real for them to
// follow, the weighted squares left fall by about 1 for each term added
// in each coordinate, give or take the square root of twice that count.
// A fall past 5 of those is taken as real.
int
evident_order(int lowest, int highest, const Sky_wcs &from,
    const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars,
    const std::vector<Pair> &fit_set, double scale_arcsec,
    double unexplained, double unit)
{
    lowest = std::max(lowest, 1);
    if (highest <= lowest) {
        return std::max(highest, 1);
    }
    std::vector<double> left(static_cast<std::size_t>(highest + 1), 0.0);
    std::vector<double> unused;
    for (int order = lowest; order <= highest; ++order) {
        Sky_wcs trial = from;
        if (!fit_plate(trial, order, sources, stars, fit_set, scale_arcsec,
                unexplained, unit, unused,
                left[static_cast<std::size_t>(order)])) {
            highest = order - 1;
            break;
        }
    }
    for (int order = lowest; order < highest; ++order) {
        bool enough = true;
        for (int higher = order + 1; higher <= highest; ++higher) {
            const double added =
                2.0 * (poly_terms(higher) - poly_terms(order));
            if (left[static_cast<std::size_t>(order)] -
                left[static_cast<std::size_t>(higher)] >
                added + 5.0 * std::sqrt(2.0 * added)) {
                enough = false;
                break;
            }
        }
        if (enough) {
            return order;
        }
    }
    return std::max(highest, 1);
}

// A pair's residual: the source's place by the solution less the star's,
// in arcseconds on the sky. `used` is left false.
Star_residual
residual_of(const Sky_wcs &wcs, const Source &s,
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

// A printf format filled with up to 4 numbers, as a string.
std::string
text(const char *format, double a, double b = 0.0, double c = 0.0,
    double d = 0.0)
{
    char buffer[300];
    std::snprintf(buffer, sizeof buffer, format, a, b, c, d);
    return buffer;
}

// The highest order, up to the one asked for, that the stars of the fit
// support, and in `why` the reason when that is lower.
int
supported_order(int asked, int count, int cells,
    const Solve_options &options, std::string &why)
{
    int order = asked;
    while (order > 1 &&
        count < options.stars_per_term * poly_terms(order)) {
        --order;
    }
    if (order < asked) {
        why = text("%.0f clean stars are too few for order %.0f, which "
            "has %.0f terms and needs %.0f stars for each", count, asked,
            poly_terms(asked), options.stars_per_term);
    }
    if (order > 1 && cells < options.min_cells) {
        order = 1;
        why = text("the clean stars lie in only %.0f of the frame's 9 "
            "parts, and a polynomial cannot be trusted where no star "
            "holds it", cells);
    }
    return order;
}

}  // namespace

// Tries each transformation the triangles give: matches sources to stars,
// fits, and repeats until the fit settles, with the distortion's order
// chosen by what the stars support. The first one confirmed ends the
// search: it is the solution, or, when a refusal applies, the frame is
// left unsolved with the refusal as `reason`.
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

    Sky_wcs start_sky;
    Linear_wcs &start = start_sky.linear;
    start.crval_ra = hint.ra_deg;
    start.crval_dec = hint.dec_deg;
    start.crpix_x = 0.5 * (width - 1);
    start.crpix_y = 0.5 * (height - 1);
    const std::vector<Match_point> hint_plane =
        project_stars(start_sky, stars);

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
    const int order_asked = std::min(k_sip_max_order,
        std::max(1, options.distortion_order));
    out.order_asked = order_asked;
    const double first_radius = 2.0 * options.ratio_tolerance *
        half_diagonal * hint.scale_arcsec;
    const int n_verify = std::min<int>(options.verify_sources,
        static_cast<int>(bright.size()));
    // The first test of a transformation uses the brightest sources, and
    // goes on down the list until as many clean ones are among them: in a
    // crowded field every one of the brightest may be saturated, and only
    // clean sources can be fitted.
    const std::vector<int> brightest(bright.begin(),
        bright.begin() + n_verify);
    std::vector<int> verify_sources = brightest;
    int clean = 0;
    for (int si : brightest) {
        clean += (sources[static_cast<std::size_t>(si)].flags &
            k_unfit_source) == 0;
    }
    for (std::size_t i = static_cast<std::size_t>(n_verify);
        i < bright.size() && clean < n_verify; ++i) {
        verify_sources.push_back(bright[i]);
        clean += (sources[static_cast<std::size_t>(bright[i])].flags &
            k_unfit_source) == 0;
    }
    const int n_reach = static_cast<int>(verify_sources.size());
    const std::vector<int> verify_stars(all_stars.begin(),
        all_stars.begin() + std::max(star_share(n_reach,
        static_cast<int>(stars.size())),
        std::min<int>(n_reach, static_cast<int>(stars.size()))));

    std::string best_failure;
    std::string refusal;
    for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
        const Similarity &c = candidates[ci];
        out.candidates_tried = static_cast<int>(ci) + 1;
        // The transformation as a starting solution.
        Sky_wcs sky = start_sky;
        Linear_wcs &wcs = sky.linear;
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
        std::vector<double> covariance;
        std::string failure;
        std::string count_reason;
        bool settled = false;
        int rounds = 0;
        int order_fitted = 0;
        int ceiling = order_asked;
        double chi2 = 0.0;
        for (int round = 0; round < options.max_rounds; ++round) {
            const std::vector<Match_point> plane = project_stars(sky, stars);
            pairs = match_pairs(sky, sources,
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
            // The first 2 fits are linear: the distortion is fitted once
            // every source has been matched under a linear solution. The
            // highest order the stars can hold never rises again after it
            // fell.
            int order = 1;
            if (round >= 2) {
                std::string why;
                const int supported = supported_order(order_asked,
                    static_cast<int>(fit_set.size()),
                    cells_covered(sources, fit_set, width, height), options,
                    why);
                if (supported < ceiling) {
                    ceiling = supported;
                    count_reason = why;
                }
                order = ceiling;
                if (options.order_by_evidence) {
                    order = evident_order(std::min(order_fitted, ceiling),
                        ceiling, sky, sources, stars, fit_set,
                        hint.scale_arcsec, unexplained, half_diagonal);
                }
            }
            const bool order_reached = order == order_fitted &&
                (round >= 2 || order_asked == 1);
            const bool same = round > 0 &&
                fit_set.size() == last_fit_set.size() &&
                std::equal(fit_set.begin(), fit_set.end(),
                last_fit_set.begin(), [](const Pair &a, const Pair &b) {
                    return a.source == b.source && a.star == b.star;
                });
            if ((same || settled) && order_reached) {
                break;
            }
            const Sky_wcs before = sky;
            if (!fit_plate(sky, order, sources, stars, fit_set,
                    hint.scale_arcsec, unexplained, half_diagonal,
                    covariance, chi2)) {
                failure = "the fit could not be made";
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
                pixel_to_sky(sky, x, y, ra_after, dec_after);
                moved = std::max(moved, 3600.0 * angular_separation_deg(
                    ra_before, dec_before, ra_after, dec_after));
            }
            settled = round > 0 && order == order_fitted && moved < 1.0e-3;
            order_fitted = order;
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
                const Star_residual r = residual_of(sky, s, star, pair);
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
        // The refusals: a solution that is the frame's beyond doubt, but
        // not one to measure with.
        const double scale = wcs_scale_arcsec(wcs);
        int bright_matched = 0;
        const bool confirmed = failure.empty();
        if (confirmed) {
            std::vector<char> is_matched(sources.size(), 0);
            for (const Pair &pair : pairs) {
                is_matched[static_cast<std::size_t>(pair.source)] = 1;
            }
            for (int si : brightest) {
                bright_matched += is_matched[static_cast<std::size_t>(si)];
            }
            const double off = scale / hint.scale_arcsec - 1.0;
            if (std::fabs(off) > hint.scale_tolerance) {
                failure = text("the fitted pixel scale, %.5f arcsec, is "
                    "%+.2f%% from the guess, and %.2f%% is allowed", scale,
                    100.0 * off, 100.0 * hint.scale_tolerance);
            } else if (unexplained > options.max_unexplained_pixels * scale) {
                failure = text("the stars scatter by %.3f arcsec (%.2f "
                    "pixel) beyond their own uncertainties, and the limit "
                    "is %.2f pixel", unexplained, unexplained / scale,
                    options.max_unexplained_pixels);
                failure += order_fitted < 2 ?
                    "; no distortion was fitted" :
                    text("; distortion was fitted to order %.0f",
                    order_fitted);
            } else if (bright_matched <
                options.min_bright_share * n_verify) {
                failure = text("only %.0f of the %.0f brightest sources "
                    "are on a catalog star, and %.0f%% must be",
                    bright_matched, n_verify,
                    100.0 * options.min_bright_share);
            }
        }
        if (!failure.empty()) {
            if (confirmed) {
                // This is the frame's solution beyond doubt, so no other
                // transformation can be: the rest are not tried. On a
                // crowded real frame they took 13.6 seconds each, 30
                // rounds without settling, before being given up.
                refusal = text("%.0f sources fell on a catalog star, and "
                    "the solution is refused: ",
                    static_cast<double>(pairs.size())) + failure;
                break;
            }
            if (best_failure.empty()) {
                best_failure = failure;
            }
            continue;
        }

        out.solved = true;
        out.reverse_error_pixels = fit_sip_reverse(sky, width, height);
        out.distortion_pixels = sip_largest_shift(sky, width, height);
        out.wcs = sky;
        out.scale_arcsec = scale;
        out.rotation_deg = wcs_rotation_deg(wcs);
        out.mirrored = wcs_mirrored(wcs);
        out.order_used = order_fitted;
        if (order_fitted < order_asked) {
            if (order_fitted < ceiling) {
                out.order_reason = order_fitted < 2 ?
                    "the stars show no distortion that a linear fit does "
                    "not follow" :
                    text("the stars show no distortion beyond order %.0f",
                    order_fitted);
            } else {
                out.order_reason = count_reason;
            }
        }
        out.covariance = covariance;
        out.fit_unit = half_diagonal;
        out.bright_tried = n_verify;
        out.bright_matched = bright_matched;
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
            Star_residual r = residual_of(sky, s, star, pair);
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
    out.reason = !refusal.empty() ? refusal :
        "no transformation was confirmed; the best: " + best_failure;
    return out;
}

double
// The square root of the fitted polynomial's variance at the pixel, from
// the solution's covariance. Not-a-number when the frame is not solved or
// the covariance is not the size of a polynomial's.
solution_sigma_arcsec(const Plate_solution &solution, double x, double y)
{
    int order = 0;
    while (order <= k_sip_max_order && static_cast<std::size_t>(
        poly_terms(order) * poly_terms(order)) !=
        solution.covariance.size()) {
        ++order;
    }
    if (!solution.solved || order < 1 || order > k_sip_max_order) {
        return std::nan("");
    }
    const int n = poly_terms(order);
    double basis[21];
    poly_basis(order, (x - solution.wcs.linear.crpix_x) / solution.fit_unit,
        (y - solution.wcs.linear.crpix_y) / solution.fit_unit, basis);
    double variance = 0.0;
    for (int a = 0; a < n; ++a) {
        for (int b = 0; b < n; ++b) {
            variance += basis[a] * basis[b] *
                solution.covariance[static_cast<std::size_t>(a * n + b)];
        }
    }
    return std::sqrt(std::max(0.0, variance));
}

}  // namespace objectica
