// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          zero_point_test.cpp
// Purpose:       Tests of the brightness scale: a known zero point and
//                color term recovered from invented stars, stars that do
//                not belong set aside, the cases with too little to fit,
//                the limiting magnitude, and the header cards.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "test_util.hpp"
#include "zero_point.hpp"

using namespace objectica;

namespace {

constexpr double k_zero = 26.40;    // at the pivot color
constexpr double k_slope = -0.17;
constexpr double k_pivot = 0.82;
// The flux uncertainty the sky gives every source, camera units.
constexpr double k_sky_sigma = 40.0;

struct Field {
    std::vector<Source> sources;
    std::vector<Reference_star> stars;
    std::vector<Star_residual> matched;
};

// `count` stars from G 10 to 18 and BP - RP from `color_low` to
// `color_high`, each measured with the noise of the sky and of its own
// light, and `extra_mag` of scatter no uncertainty owns up to.
Field
make_field(unsigned seed, int count, double color_low, double color_high,
    double extra_mag)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> normal(0.0, 1.0);
    Field f;
    for (int i = 0; i < count; ++i) {
        Reference_star star;
        star.source_id = 500 + i;
        star.g_mag = 10.0 + 8.0 * unit(rng);
        const double color =
            color_low + (color_high - color_low) * unit(rng);
        star.bp_mag = star.g_mag + 0.4 * color;
        star.rp_mag = star.bp_mag - color;
        const double true_flux = std::pow(10.0, -0.4 * (star.g_mag -
            k_zero - k_slope * (color - k_pivot) + extra_mag * normal(rng)));
        Source s;
        // 4 camera units to the electron: the star's own light adds
        // noise of the square root of flux over 4.
        s.sigma_flux = std::sqrt(k_sky_sigma * k_sky_sigma +
            true_flux / 4.0);
        s.flux = true_flux + s.sigma_flux * normal(rng);
        s.x = 100.0 + i;
        s.y = 50.0;
        Star_residual pair;
        pair.source = static_cast<int>(f.sources.size());
        pair.star = static_cast<int>(f.stars.size());
        pair.used = true;
        f.sources.push_back(s);
        f.stars.push_back(star);
        f.matched.push_back(pair);
    }
    return f;
}

// From 1500 invented stars the fit must give the zero point and color term
// back within 5 of their own uncertainties, use nearly every star and report
// their range. magnitude_of must apply the scale and the color term and
// give no magnitude for a flux not above 0, and another pivot color must
// move the zero point along the same line.
void
test_recovers()
{
    const Field f = make_field(7, 1500, 0.3, 2.2, 0.0);
    const Zero_point got = fit_zero_point(f.sources, f.stars, f.matched,
        Zero_point_options());
    test::check(got.fitted, "fitted (" + got.reason + ")");
    test::check(got.band == "Gaia G" && got.color_pivot == k_pivot,
        "the band and the color it is stated at");
    test::check(std::fabs(got.zero_point - k_zero) <
        5.0 * got.sigma_zero_point && got.sigma_zero_point < 0.002,
        "zero point within 5 of its own uncertainties, got " +
        std::to_string(got.zero_point) + " +/- " +
        std::to_string(got.sigma_zero_point));
    test::check(got.color_fitted && std::fabs(got.color_term - k_slope) <
        5.0 * got.sigma_color_term && got.sigma_color_term < 0.004,
        "color term likewise, got " + std::to_string(got.color_term) +
        " +/- " + std::to_string(got.sigma_color_term));
    test::check(got.stars_candidate == 1500 &&
        got.stars_used > 0.97 * 1500, "nearly every star used, got " +
        std::to_string(got.stars_used));
    test::check(got.unexplained_mag <= 0.006,
        "errors that are owned leave nothing unexplained, got " +
        std::to_string(got.unexplained_mag));
    test::check(got.brightest_used < 10.1 && got.faintest_used > 17.5 &&
        got.color_low > 0.3 && got.color_low < 0.5 &&
        got.color_high > 2.0 && got.color_high < 2.2,
        "the range of the stars used is reported");
    test::check(got.stars.size() == 1500, "every candidate is listed");

    // A source's magnitude on that scale.
    const Magnitude sunlike = magnitude_of(got, 1.0e4, 50.0, k_pivot);
    test::check(std::fabs(sunlike.mag - (got.zero_point - 10.0)) < 1e-12,
        "at the pivot color the color term adds nothing");
    test::check(std::fabs(sunlike.sigma - std::hypot(1.0857362 * 0.005,
        got.sigma_zero_point)) < 1e-6,
        "its uncertainty is the flux's and the zero point's");
    const Magnitude red = magnitude_of(got, 1.0e4, 50.0, k_pivot + 1.0);
    test::check(std::fabs(red.mag - sunlike.mag - got.color_term) < 1e-12 &&
        red.sigma > sunlike.sigma, "a redder source takes the color term");
    test::check(std::isnan(magnitude_of(got, 0.0, 50.0, k_pivot).mag) &&
        std::isnan(magnitude_of(got, -5.0, 50.0, k_pivot).mag),
        "no magnitude for a flux not above 0");
    test::check(std::isnan(magnitude_of(Zero_point(), 1.0e4, 50.0,
        k_pivot).mag), "nor on a scale that was not fitted");

    // Stated at another color, the zero point moves along the color term.
    Zero_point_options blue;
    blue.color_pivot = 0.32;
    const Zero_point moved = fit_zero_point(f.sources, f.stars, f.matched,
        blue);
    test::check(moved.fitted && std::fabs(moved.zero_point -
        (got.zero_point - 0.5 * got.color_term)) < 0.002,
        "another pivot: the same line");
}

// Scatter no uncertainty owns up to is found and reported, and stars far
// off are set aside.
void
test_scatter_and_outliers()
{
    Field f = make_field(8, 1200, 0.3, 2.2, 0.03);
    // 60 variable stars, half a magnitude off either way.
    for (std::size_t i = 0; i < 60; ++i) {
        f.sources[i * 20].flux *= (i % 2 == 0) ? 1.6 : 0.6;
    }
    const Zero_point got = fit_zero_point(f.sources, f.stars, f.matched,
        Zero_point_options());
    test::check(got.fitted && std::fabs(got.zero_point - k_zero) < 0.01 &&
        std::fabs(got.color_term - k_slope) < 0.01,
        "60 variable stars do not move the scale, got " +
        std::to_string(got.zero_point) + " and " +
        std::to_string(got.color_term));
    test::check(got.unexplained_mag > 0.022 && got.unexplained_mag < 0.038,
        "0.03 magnitude of unowned scatter is found, got " +
        std::to_string(got.unexplained_mag));
    int outliers_used = 0;
    for (const Star_magnitude &m : got.stars) {
        if (m.source % 20 == 0 && m.source < 1200 && m.used &&
            std::fabs(m.d_mag) > 0.3) {
            ++outliers_used;
        }
    }
    test::check(outliers_used == 0 && got.stars_used < 1200 - 40,
        "the variable stars are set aside");
}

// Sources and stars that are no clean measurement of 1 steady star take
// no part.
void
test_flags()
{
    Field f = make_field(9, 400, 0.3, 2.2, 0.0);
    const std::uint16_t source_flags[] = {k_src_saturated, k_src_blended,
        k_src_edge, k_src_bad, k_src_trailed, k_src_shape_differs,
        k_src_not_measured};
    const std::uint16_t star_flags[] = {k_ref_no_color, k_ref_duplicated,
        k_ref_poor_fit, k_ref_no_magnitude};
    int marked = 0;
    for (std::size_t i = 0; i < 7; ++i) {
        f.sources[i * 3].flags |= source_flags[i];
        f.sources[i * 3].flux *= 3.0;
        ++marked;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        f.stars[100 + i * 3].flags |= star_flags[i];
        f.sources[100 + i * 3].flux *= 3.0;
        ++marked;
    }
    f.stars[200].bp_mag = std::nan("");
    f.sources[201].flux = -3.0;
    f.sources[202].sigma_flux = 0.0;
    // Too faint to trust: 6 times its uncertainty where 10 is asked.
    f.sources[203].sigma_flux = f.sources[203].flux / 6.0;
    f.sources[203].flux *= 3.0;
    f.sources[203].sigma_flux *= 3.0;
    marked += 4;
    const Zero_point got = fit_zero_point(f.sources, f.stars, f.matched,
        Zero_point_options());
    test::check(got.fitted && got.stars_candidate == 400 - marked,
        "flagged sources and stars are no candidates, got " +
        std::to_string(got.stars_candidate));
    test::check(std::fabs(got.zero_point - k_zero) < 0.01,
        "and do not move the zero point");
    Zero_point_options any;
    any.min_snr = 0.0;
    test::check(fit_zero_point(f.sources, f.stars, f.matched, any)
        .stars_candidate == 400 - marked + 1,
        "with no limit on faintness the faint one is a candidate");
}

// 6 stars or none must give no scale and no cards; 14 stars, or 600 of 1
// color, a zero point with no color term and the reason; and stars that
// agree on nothing either a refusal or a fit with its scatter stated.
void
test_too_little()
{
    const Field few = make_field(10, 6, 0.3, 2.2, 0.0);
    Zero_point got = fit_zero_point(few.sources, few.stars, few.matched,
        Zero_point_options());
    test::check(!got.fitted &&
        got.reason.find("only 6") != std::string::npos &&
        std::isnan(got.limiting_mag), "6 stars: " + got.reason);
    got = fit_zero_point({}, {}, {}, Zero_point_options());
    test::check(!got.fitted && !got.reason.empty(), "nothing at all");
    test::check(zero_point_cards(got).empty(),
        "a scale that was not fitted writes no card");

    // Enough for a zero point, too few for a color term.
    const Field dozen = make_field(11, 14, 0.3, 2.2, 0.0);
    got = fit_zero_point(dozen.sources, dozen.stars, dozen.matched,
        Zero_point_options());
    test::check(got.fitted && !got.color_fitted && got.color_term == 0.0 &&
        got.sigma_color_term == 0.0 &&
        got.color_reason.find("too few") != std::string::npos,
        "14 stars: no color term: " + got.color_reason);

    // Plenty of stars, all of one color.
    const Field narrow = make_field(12, 600, 0.80, 0.95, 0.0);
    got = fit_zero_point(narrow.sources, narrow.stars, narrow.matched,
        Zero_point_options());
    test::check(got.fitted && !got.color_fitted &&
        got.color_reason.find("span") != std::string::npos,
        "one color: no color term: " + got.color_reason);
    test::check(std::fabs(got.zero_point - k_zero) < 0.02,
        "one color near the pivot: the zero point is still right, got " +
        std::to_string(got.zero_point));

    // Stars that agree on nothing.
    Field wild = make_field(13, 40, 0.3, 2.2, 0.0);
    std::mt19937 rng(14);
    std::uniform_real_distribution<double> spread(-4.0, 4.0);
    for (Source &s : wild.sources) {
        s.flux *= std::pow(10.0, spread(rng));
        s.sigma_flux = 1.0e-3 * s.flux;
    }
    Zero_point_options strict;
    strict.min_stars = 30;
    strict.floor_mag = 0.001;
    got = fit_zero_point(wild.sources, wild.stars, wild.matched, strict);
    test::check(got.fitted || got.reason.find("agree") != std::string::npos,
        "stars that agree on nothing: reported: " + got.reason);
    test::check(!got.fitted || got.unexplained_mag > 1.0,
        "or fitted with the scatter stated, got " +
        std::to_string(got.unexplained_mag));
}

// With 300 faint sources at the sky's noise the limiting magnitude must be
// that of a flux 5 times that noise, and 0.75 magnitude brighter at 10
// sigma. A frame with no faint source gives none.
void
test_limiting_magnitude()
{
    Field f = make_field(15, 800, 0.3, 2.2, 0.0);
    // Faint sources that are on no star: the sky's noise alone.
    std::mt19937 rng(16);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (int i = 0; i < 300; ++i) {
        Source s;
        s.flux = k_sky_sigma * (3.0 + 5.0 * unit(rng));
        s.sigma_flux = std::sqrt(k_sky_sigma * k_sky_sigma + s.flux / 4.0);
        f.sources.push_back(s);
    }
    const Zero_point got = fit_zero_point(f.sources, f.stars, f.matched,
        Zero_point_options());
    // 5 times the sky's 40 units is a flux of 200.
    const double expected = k_zero - 2.5 * std::log10(5.0 * k_sky_sigma);
    test::check(got.fitted && got.limit_snr == 5.0 &&
        std::fabs(got.limiting_mag - expected) < 0.05,
        "a 5 sigma star at the sky's noise, got " +
        std::to_string(got.limiting_mag) + " for " +
        std::to_string(expected));
    test::check(got.faint_sigma_flux > 40.0 && got.faint_sigma_flux < 42.0,
        "from the faint sources' flux uncertainty, got " +
        std::to_string(got.faint_sigma_flux));
    Zero_point_options ten;
    ten.limit_snr = 10.0;
    const Zero_point shallower = fit_zero_point(f.sources, f.stars,
        f.matched, ten);
    test::check(std::fabs(got.limiting_mag - shallower.limiting_mag -
        2.5 * std::log10(2.0)) < 1e-9,
        "10 sigma is 0.75 magnitude brighter");

    // A frame of bright stars only has nothing to judge by.
    Field bright = make_field(17, 300, 0.3, 2.2, 0.0);
    for (std::size_t i = 0; i < bright.sources.size(); ++i) {
        bright.sources[i].flux = std::max(bright.sources[i].flux, 1.0e4);
        bright.sources[i].sigma_flux = 60.0;
    }
    const Zero_point none = fit_zero_point(bright.sources, bright.stars,
        bright.matched, Zero_point_options());
    test::check(std::isnan(none.limiting_mag),
        "no faint source: no limiting magnitude");
}

// The cards of a fitted scale must hold the zero point, color term, pivot
// color, band, star count and limiting magnitude, every one a keyword of 8
// characters at most that is_zero_point_key knows as its own.
void
test_cards()
{
    const Field f = make_field(18, 500, 0.3, 2.2, 0.0);
    Field with_faint = f;
    for (int i = 0; i < 20; ++i) {
        Source s;
        s.flux = 200.0;
        s.sigma_flux = 41.0;
        with_faint.sources.push_back(s);
    }
    const Zero_point got = fit_zero_point(with_faint.sources,
        with_faint.stars, with_faint.matched, Zero_point_options());
    Header header;
    for (const Card &card : zero_point_cards(got)) {
        test::check(is_zero_point_key(card.key) && card.key.size() <= 8,
            card.key + " is a brightness scale keyword");
        header.add(card);
    }
    test::check(std::fabs(header.number("OBJZP").value_or(0.0) -
        got.zero_point) < 1e-6 && std::fabs(header.number("OBJCTERM")
        .value_or(9.0) - got.color_term) < 1e-6 &&
        header.number("OBJZPCOL").value_or(0.0) == k_pivot,
        "the scale is in the cards");
    test::check(header.text("OBJZPBND").value_or("") == "Gaia G" &&
        header.find("OBJZPN")->value == std::to_string(got.stars_used),
        "with its band and its star count");
    test::check(header.has("OBJLIMAG") &&
        header.number("OBJLIMSN").value_or(0.0) == 5.0,
        "and the limiting magnitude");
    test::check(!is_zero_point_key("OBJNFIT") &&
        !is_zero_point_key("CRVAL1") && !is_zero_point_key("EXPTIME"),
        "other keywords are not its own");
}

}  // namespace

// Runs the brightness scale tests: recovery, scatter and outliers, flags,
// too little to fit, the limiting magnitude and the cards.
int
main()
{
    test_recovers();
    test_scatter_and_outliers();
    test_flags();
    test_too_little();
    test_limiting_magnitude();
    test_cards();
    return test::test_result();
}
