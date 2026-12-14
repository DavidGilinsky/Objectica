// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sky_sources_test.cpp
// Purpose:       Tests of a solved frame's sources on the sky: the check
//                of claimed uncertainties against the reference stars,
//                the positions and magnitudes with corrected
//                uncertainties, the table columns and the header cards.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "sky_sources.hpp"
#include "synth_sky.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr int k_width = 3000;
constexpr int k_height = 2000;

struct Field {
    std::vector<Reference_star> stars;
    std::vector<Source> sources;
    Plate_solution solution;
    Zero_point zero;
};

// An invented field, solved. Each position is given `extra_pixels` more
// error than its uncertainty says, and every stated uncertainty is
// divided by `understated`.
Field
make_field(unsigned seed, double extra_pixels, double understated)
{
    std::mt19937 rng(seed);
    std::normal_distribution<double> normal(0.0, 1.0);
    Field f;
    Sky_wcs truth;
    truth.linear = synth::make_wcs(150.0, 20.0, k_width, k_height, 1.2,
        25.0, false);
    Solve_hint hint;
    hint.ra_deg = 150.02;
    hint.dec_deg = 20.01;
    hint.scale_arcsec = 1.21;
    f.stars = synth::make_stars(rng, hint.ra_deg, hint.dec_deg, 0.95, 15000);
    // Colors, so a brightness scale can be fitted.
    for (std::size_t i = 0; i < f.stars.size(); ++i) {
        const double color = 0.4 + 0.001 * static_cast<double>(i % 1500);
        f.stars[i].bp_mag = f.stars[i].g_mag + 0.4 * color;
        f.stars[i].rp_mag = f.stars[i].bp_mag - color;
    }
    f.sources = synth::make_sources(rng, f.stars, truth, k_width, k_height,
        synth::Frame_options());
    for (Source &s : f.sources) {
        s.x += extra_pixels * normal(rng);
        s.y += extra_pixels * normal(rng);
        s.sigma_x /= understated;
        s.sigma_y /= understated;
        // A flux uncertainty of 2% and no less, which the invented fluxes
        // (0.2 magnitude of scatter) do not live up to.
        s.sigma_flux = 0.02 * s.flux;
    }
    Solve_options options;
    options.max_unexplained_pixels = 1.0;
    f.solution = solve_plate(f.sources, f.stars, k_width, k_height, hint,
        options);
    f.zero = fit_zero_point(f.sources, f.stars, f.solution.residuals,
        Zero_point_options());
    return f;
}

// The check of claimed uncertainties against the reference stars: claims
// that are right must be left nearly alone, flux claims 10 times too small
// found and corrected, position claims of half their size given a factor
// near 2, and 0.12 arcsecond nobody claimed found as a floor. With no
// solution nothing is checked.
void
test_check()
{
    // Claims that are right.
    const Field right = make_field(1, 0.0, 1.0);
    test::check(right.solution.solved && right.zero.fitted,
        "the invented field is solved (" + right.solution.reason + ")");
    Frame_errors errors = check_frame_errors(right.sources, right.stars,
        right.solution, right.zero, Error_model_options());
    test::check(errors.position.checked &&
        errors.position.count == 2 * right.solution.stars_used,
        "2 residuals from each star fitted");
    test::check(errors.position.ratio_before > 0.85 &&
        errors.position.ratio_before < 1.1 && errors.position.scale < 1.1 &&
        errors.position.floor < 0.03,
        "claims that are right are left nearly alone, got " +
        std::to_string(errors.position.ratio_before) + ", " +
        std::to_string(errors.position.scale) + ", " +
        std::to_string(errors.position.floor));
    // The invented fluxes scatter by 0.2 magnitude and claim 0.02.
    test::check(errors.brightness.checked &&
        errors.brightness.ratio_before > 5.0 &&
        std::fabs(errors.brightness.ratio_after - 1.0) < 0.15,
        "flux claims 10 times too small are found and corrected, got " +
        std::to_string(errors.brightness.ratio_before) + " then " +
        std::to_string(errors.brightness.ratio_after));

    // Every position uncertainty stated at half its true size.
    const Field half = make_field(2, 0.0, 2.0);
    errors = check_frame_errors(half.sources, half.stars, half.solution,
        half.zero, Error_model_options());
    test::check(half.solution.solved && errors.position.scale > 1.6 &&
        errors.position.scale < 2.4,
        "claims half their true size get a factor near 2, got " +
        std::to_string(errors.position.scale));

    // 0.1 pixel (0.12 arcsecond) that no uncertainty owns up to.
    const Field floor = make_field(3, 0.1, 1.0);
    errors = check_frame_errors(floor.sources, floor.stars, floor.solution,
        floor.zero, Error_model_options());
    test::check(floor.solution.solved && errors.position.floor > 0.09 &&
        errors.position.floor < 0.15 && errors.position.scale < 1.15,
        "0.12 arcsecond of unowned error comes out as a floor, got " +
        std::to_string(errors.position.floor) + " with a factor of " +
        std::to_string(errors.position.scale));
    test::check(std::fabs(errors.position.ratio_after - 1.0) < 0.1,
        "and the corrected claims fit the residuals, got " +
        std::to_string(errors.position.ratio_after));

    // Nothing solved, nothing checked.
    errors = check_frame_errors(right.sources, right.stars, Plate_solution(),
        Zero_point(), Error_model_options());
    test::check(!errors.position.checked && !errors.brightness.checked &&
        errors.position.scale == 1.0 && errors.position.floor == 0.0,
        "no solution: no check, and claims untouched");
}

// Each source of a solved field must get the solution's position for its
// pixel, an uncertainty made of its own, corrected, and the solution's, a
// magnitude on the frame's scale, and, when on a catalog star, that star's
// magnitude and its residual. A source not measured, a flux not above 0 and
// an unsolved frame must give not-a-number where there is no value.
void
test_sky()
{
    const Field f = make_field(3, 0.1, 1.0);
    const Frame_errors errors = check_frame_errors(f.sources, f.stars,
        f.solution, f.zero, Error_model_options());
    const std::vector<Sky_source> sky = sky_sources(f.sources, f.stars,
        f.solution, f.zero, errors);
    test::check_eq(sky.size(), f.sources.size(), "1 entry for each source");

    const Source &s = f.sources[40];
    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(f.solution.wcs, s.x, s.y, ra, dec);
    test::check(sky[40].ra_deg == ra && sky[40].dec_deg == dec,
        "the position is the solution's for that pixel");
    // The source's own uncertainty on the sky is its pixel uncertainty
    // times the scale here, where sigma_x and sigma_y are equal; the
    // check's factor and floor and the solution's own are then added.
    const double own = s.sigma_x * f.solution.scale_arcsec;
    const double expected = std::hypot(errors.position.apply(own),
        solution_sigma_arcsec(f.solution, s.x, s.y));
    test::check(std::fabs(sky[40].sigma_ra_arcsec - expected) <
        0.002 * expected && std::fabs(sky[40].sigma_dec_arcsec - expected) <
        0.002 * expected, "the uncertainty is the source's own, corrected, "
        "and the solution's, got " +
        std::to_string(sky[40].sigma_ra_arcsec) + " for " +
        std::to_string(expected));
    test::check(sky[40].sigma_ra_arcsec > errors.position.floor,
        "never under the floor");
    test::check(std::fabs(sky[40].mag -
        (f.zero.zero_point - 2.5 * std::log10(s.flux))) < 1e-12 &&
        sky[40].sigma_mag >= errors.brightness.floor,
        "the magnitude is on the frame's scale at its pivot color");

    int on_star = 0;
    bool consistent = true;
    for (const Star_residual &r : f.solution.residuals) {
        const Sky_source &k = sky[static_cast<std::size_t>(r.source)];
        ++on_star;
        consistent = consistent && k.on_star && k.star_g ==
            f.stars[static_cast<std::size_t>(r.star)].g_mag &&
            k.d_ra_arcsec == r.d_ra_arcsec;
    }
    int marked = 0;
    for (const Sky_source &k : sky) {
        marked += k.on_star;
        if (!k.on_star) {
            consistent = consistent && std::isnan(k.star_g) &&
                std::isnan(k.d_dec_arcsec);
        }
    }
    test::check(consistent && marked == on_star && on_star > 500,
        "sources on a catalog star carry its magnitude and their residual");

    // A source that was not measured has no place on the sky.
    std::vector<Source> with_bad = f.sources;
    with_bad[7].flags |= k_src_not_measured;
    with_bad[8].flux = -1.0;
    const std::vector<Sky_source> again = sky_sources(with_bad, f.stars,
        f.solution, f.zero, errors);
    test::check(std::isnan(again[7].ra_deg) &&
        std::isnan(again[7].sigma_ra_arcsec) && std::isnan(again[7].mag),
        "not measured: no position");
    test::check(std::isfinite(again[8].ra_deg) && std::isnan(again[8].mag),
        "a flux not above 0: a position and no magnitude");
    const std::vector<Sky_source> unsolved = sky_sources(f.sources, f.stars,
        Plate_solution(), Zero_point(), Frame_errors());
    test::check(unsolved.size() == f.sources.size() &&
        std::isnan(unsolved[40].ra_deg) && !unsolved[40].on_star,
        "no solution: no positions");
}

// add_sky_columns must add 9 columns holding the sky values, replace them
// when called again, and leave the table readable as sources. The check's
// cards must carry its factor, floor and count under keywords of at most 8
// characters that is_frame_error_key knows as its own.
void
test_table_and_cards()
{
    const Field f = make_field(3, 0.1, 1.0);
    const Frame_errors errors = check_frame_errors(f.sources, f.stars,
        f.solution, f.zero, Error_model_options());
    const std::vector<Sky_source> sky = sky_sources(f.sources, f.stars,
        f.solution, f.zero, errors);
    Fits_table table = sources_to_table(f.sources);
    const std::size_t before = table.columns.size();
    add_sky_columns(table, sky);
    test::check_eq(table.columns.size(), before + 9, "9 columns added");
    const Table_column *ra = table.column("RA");
    const Table_column *sigma = table.column("SIGMA_DEC");
    const Table_column *star = table.column("STAR_G");
    test::check(ra != nullptr && sigma != nullptr && star != nullptr &&
        ra->values.size() == f.sources.size() && ra->unit == "deg" &&
        sigma->unit == "arcsec" && ra->values[40] == sky[40].ra_deg &&
        sigma->values[40] == sky[40].sigma_dec_arcsec,
        "the columns hold the sky values");
    // Added again, they are replaced, and the sources still read back.
    add_sky_columns(table, sky);
    test::check_eq(table.columns.size(), before + 9,
        "added twice, the columns are replaced");
    const std::vector<Source> back = sources_from_table(table);
    test::check(back.size() == f.sources.size() && back[40].x ==
        f.sources[40].x, "a table with sky columns still reads as sources");

    Header header;
    for (const Card &card : frame_error_cards(errors)) {
        test::check(is_frame_error_key(card.key) && card.key.size() <= 8,
            card.key + " is a keyword of the check");
        header.add(card);
    }
    test::check(std::fabs(header.number("OBJPFLOR").value_or(0.0) -
        errors.position.floor) < 1e-6 &&
        header.number("OBJPSCAL").value_or(0.0) >= 1.0 &&
        header.find("OBJPN")->value ==
        std::to_string(f.solution.stars_used) && header.has("OBJMSCAL"),
        "the check is in the cards");
    test::check(frame_error_cards(Frame_errors()).empty(),
        "no check, no cards");
    test::check(!is_frame_error_key("OBJZP") && !is_frame_error_key("RA"),
        "other keywords are not its own");
}

}  // namespace

// Runs the tests of a solved frame's sources on the sky: the check, the sky
// values, and the table columns and cards.
int
main()
{
    test_check();
    test_sky();
    test_table_and_cards();
    return test::test_result();
}
