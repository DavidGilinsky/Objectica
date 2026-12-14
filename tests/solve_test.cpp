// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve_test.cpp
// Purpose:       Tests the plate solution on invented star fields of known
//                solution.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.3.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "solve.hpp"
#include "synth_sky.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const int k_width = 3000;
const int k_height = 2000;

struct Field {
    std::vector<Reference_star> stars;
    std::vector<Source> sources;
    std::vector<int> truth;
    Sky_wcs wcs;
};

// A frame 1 degree by 0.67 at 1.2 arcseconds a pixel, and the stars of a
// cone about a guessed center that is `miss_deg` off. `corner_pixels` is
// how far lens distortion moves the frame's corner; 0 for none.
Field
make_field(unsigned seed, double ra, double dec, double rotation,
    bool mirrored, double miss_deg, Solve_hint &hint,
    double corner_pixels = 0.0,
    const synth::Frame_options &frame = synth::Frame_options())
{
    std::mt19937 rng(seed);
    Field f;
    f.wcs.linear = synth::make_wcs(ra, dec, k_width, k_height, 1.2,
        rotation, mirrored);
    // A little shear, as a real camera has.
    f.wcs.linear.cd12 *= 1.0008;
    f.wcs.linear.cd21 *= 0.9995;
    if (corner_pixels != 0.0) {
        synth::add_distortion(f.wcs, k_width, k_height, corner_pixels);
    }
    tan_deproject(ra, dec, 0.6 * miss_deg, -0.8 * miss_deg, hint.ra_deg,
        hint.dec_deg);
    f.stars = synth::make_stars(rng, hint.ra_deg, hint.dec_deg, 0.95, 15000);
    f.sources = synth::make_sources(rng, f.stars, f.wcs, k_width, k_height,
        frame, &f.truth);
    hint.scale_arcsec = 1.2 * 1.015;    // the nominal focal length is off
    hint.source = "test";
    return f;
}

// The size of the angle between 2 directions in degrees, 0 to 180.
double
turn_between(double a, double b)
{
    double d = std::fmod(a - b, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d < -180.0) {
        d += 360.0;
    }
    return std::fabs(d);
}

// How far the solution puts a pixel from where the truth does, arcseconds.
double
error_at(const Field &f, const Plate_solution &got, double x, double y)
{
    double ra = 0.0;
    double dec = 0.0;
    double ra_true = 0.0;
    double dec_true = 0.0;
    pixel_to_sky(got.wcs, x, y, ra, dec);
    pixel_to_sky(f.wcs, x, y, ra_true, dec_true);
    return 3600.0 * angular_separation_deg(ra, dec, ra_true, dec_true);
}

// Checks a solution of the field against its truth: solved, the 4 corners
// and the middle within corner_limit arcseconds and within 5 times the
// solution's own uncertainty, the scale, the rotation (degrees) and the
// orientation, and that nearly every star is matched to its own, saturated
// ones matched but not fitted. `label` begins each check's message.
void
check_solution(const std::string &label, const Field &f,
    const Plate_solution &got, double rotation, bool mirrored,
    double corner_limit)
{
    test::check(got.solved, label + ": solved (" + got.reason + ")");
    if (!got.solved) {
        return;
    }
    // The 4 corners and the middle land where the truth puts them.
    double worst = 0.0;
    const double at[5][2] = {{0.0, 0.0}, {k_width - 1.0, 0.0},
        {0.0, k_height - 1.0}, {k_width - 1.0, k_height - 1.0},
        {0.5 * k_width, 0.5 * k_height}};
    for (const auto &p : at) {
        const double error = error_at(f, got, p[0], p[1]);
        worst = std::max(worst, error);
        // And no farther off than the solution says it may be: 5 times
        // its own uncertainty in each coordinate.
        const double sigma = solution_sigma_arcsec(got, p[0], p[1]);
        test::check(sigma > 0.0 && error < 5.0 * std::sqrt(2.0) * sigma,
            label + ": error " + std::to_string(error) + " against an "
            "uncertainty of " + std::to_string(sigma));
    }
    test::check(worst < corner_limit, label + ": corners within " +
        std::to_string(corner_limit) + " arcsecond, got " +
        std::to_string(worst));
    test::check(std::fabs(got.scale_arcsec -
        wcs_scale_arcsec(f.wcs.linear)) < 6.0e-5, label + ": scale, got " +
        std::to_string(got.scale_arcsec));
    test::check(turn_between(got.rotation_deg, rotation) < 0.05,
        label + ": rotation");
    test::check(got.mirrored == mirrored, label + ": orientation");
    test::check(got.wcs.linear.crpix_x == 0.5 * (k_width - 1) &&
        got.wcs.linear.crpix_y == 0.5 * (k_height - 1),
        label + ": the reference pixel is the middle");

    // Nearly every star source is matched, and to its own star.
    int stars_seen = 0;
    for (int t : f.truth) {
        stars_seen += t >= 0;
    }
    int right = 0;
    for (const Star_residual &r : got.residuals) {
        right += f.truth[static_cast<std::size_t>(r.source)] == r.star;
    }
    test::check(got.stars_matched ==
        static_cast<int>(got.residuals.size()), label + ": residual count");
    test::check(right > 0.93 * stars_seen,
        label + ": over 93% of the stars matched to their own, got " +
        std::to_string(right) + " of " + std::to_string(stars_seen));
    test::check(static_cast<int>(got.residuals.size()) - right <
        0.01 * stars_seen + 3, label + ": under 1% matched wrongly");
    for (const Star_residual &r : got.residuals) {
        if (r.used && (f.sources[static_cast<std::size_t>(r.source)].flags &
                k_src_saturated) != 0) {
            test::check(false, label + ": a saturated source was fitted");
            break;
        }
    }
    test::check(got.stars_used > 100 && got.stars_used < got.stars_matched,
        label + ": saturated stars matched but not fitted");
    test::check(got.rms_ra > 0.02 && got.rms_ra < 0.3 &&
        got.rms_dec > 0.02 && got.rms_dec < 0.3, label + ": scatter");
    test::check(got.votes >= 20 && got.votes > 3 * got.votes_next,
        label + ": a clear majority of triangle pairs");
    test::check(got.chance_matches < 0.05 * got.stars_matched,
        label + ": far more matches than chance gives");
}

// A plain field must be solved from a guess 0.15 degree off, with no
// distortion fitted unless order 3 is insisted on, which leaves the corner
// over twice as uncertain. A mirrored field near the pole and across 0
// hours, and a hint with the rotation known, must be solved too.
void
test_solves()
{
    Solve_hint hint;
    const Field plain = make_field(11, 120.0, 31.5, 37.0, false, 0.15, hint);
    Plate_solution got = solve_plate(plain.sources, plain.stars, k_width,
        k_height, hint, Solve_options());
    check_solution("plain", plain, got, 37.0, false, 0.05);
    // Order 3 is asked for by default, and no more is fitted than the
    // stars call for: here nothing.
    test::check(got.order_asked == 3 && got.order_used == 1 &&
        got.wcs.order == 0 && got.distortion_pixels == 0.0 &&
        got.order_reason.find("no distortion") != std::string::npos,
        "plain: no distortion found, none fitted: " + got.order_reason);
    // About 80 of the 300 brightest sources of the invented frame are
    // no star.
    test::check(got.bright_tried == 300 && got.bright_matched > 200,
        "plain: the bright sources are on stars, got " +
        std::to_string(got.bright_matched));
    // Made to fit order 3 all the same, it finds next to none, and is
    // less sure of the corners.
    const double corner_linear = solution_sigma_arcsec(got, 0.0, 0.0);
    Solve_options fixed;
    fixed.order_by_evidence = false;
    got = solve_plate(plain.sources, plain.stars, k_width, k_height, hint,
        fixed);
    check_solution("plain, order 3", plain, got, 37.0, false, 0.12);
    test::check(got.order_used == 3 && got.order_reason.empty() &&
        got.distortion_pixels < 0.15,
        "plain, order 3: next to no distortion, got " +
        std::to_string(got.distortion_pixels));
    test::check(solution_sigma_arcsec(got, 0.0, 0.0) > 2.0 * corner_linear,
        "plain, order 3: the corner is over twice as uncertain");
    Solve_options linear;
    linear.distortion_order = 1;
    got = solve_plate(plain.sources, plain.stars, k_width, k_height, hint,
        linear);
    test::check(got.solved && got.order_asked == 1 && got.order_used == 1 &&
        got.order_reason.empty(), "plain, linear: as asked");
    got = solve_plate(plain.sources, plain.stars, k_width, k_height, hint,
        Solve_options());
    test::check(got.solved && std::fabs(got.hint_offset_arcsec - 540.0) <
        2.0, "plain: the guess was 0.15 degree off");
    test::check(got.hint_source == "test", "plain: the guess is named");

    // Mirrored, turned past 180, near the pole and across 0 hours.
    Solve_hint polar;
    const Field far = make_field(12, 359.95, 80.0, -160.0, true, 0.1, polar);
    got = solve_plate(far.sources, far.stars, k_width, k_height, polar,
        Solve_options());
    check_solution("polar", far, got, -160.0, true, 0.05);

    // What is known beforehand is used when right.
    Solve_hint knowing = hint;
    knowing.rotation_deg = 35.0;
    knowing.mirrored = false;
    got = solve_plate(plain.sources, plain.stars, k_width, k_height, knowing,
        Solve_options());
    check_solution("known rotation", plain, got, 37.0, false, 0.05);
}

// A lens that moves the corners by 6 pixels: the linear solution is
// refused for its scatter, and the polynomial follows the distortion.
void
test_distortion()
{
    Solve_hint hint;
    const Field f = make_field(51, 120.0, 31.5, 37.0, false, 0.1, hint, 6.0);
    Plate_solution got = solve_plate(f.sources, f.stars, k_width, k_height,
        hint, Solve_options());
    check_solution("distorted", f, got, 37.0, false, 0.12);
    test::check(got.order_used == 3 && got.wcs.order == 3 &&
        got.order_reason.empty(), "distorted: order 3");
    test::check(std::fabs(got.distortion_pixels -
        sip_largest_shift(f.wcs, k_width, k_height)) < 0.15,
        "distorted: the size of the distortion, got " +
        std::to_string(got.distortion_pixels));
    test::check(got.unexplained_arcsec < 0.08,
        "distorted: little left unexplained, got " +
        std::to_string(got.unexplained_arcsec));
    test::check(got.wcs.inverse_order == 5 &&
        got.reverse_error_pixels < 0.01,
        "distorted: the reverse polynomials are good to 0.01 pixel, got " +
        std::to_string(got.reverse_error_pixels));
    // Everywhere, not only where the checks above look.
    double worst = 0.0;
    for (int j = 0; j <= 10; ++j) {
        for (int i = 0; i <= 10; ++i) {
            worst = std::max(worst, error_at(f, got,
                (k_width - 1.0) * i / 10.0, (k_height - 1.0) * j / 10.0));
        }
    }
    test::check(worst < 0.12, "distorted: the whole frame within 0.12 "
        "arcsecond, got " + std::to_string(worst));

    // Mirrored and near the pole, with order 5 asked for: the distortion
    // is of order 3, and no more is fitted unless it is insisted on.
    Solve_hint polar;
    const Field far =
        make_field(52, 359.95, 80.0, -160.0, true, 0.1, polar, -4.0);
    Solve_options fifth;
    fifth.distortion_order = 5;
    got = solve_plate(far.sources, far.stars, k_width, k_height, polar,
        fifth);
    check_solution("distorted, polar", far, got, -160.0, true, 0.12);
    test::check(got.order_asked == 5 && got.order_used == 3 &&
        got.order_reason.find("beyond order 3") != std::string::npos,
        "order 5 asked, order 3 found: " + got.order_reason);
    fifth.order_by_evidence = false;
    got = solve_plate(far.sources, far.stars, k_width, k_height, polar,
        fifth);
    check_solution("distorted, polar, order 5", far, got, -160.0, true,
        0.4);
    test::check(got.order_used == 5 && got.wcs.inverse_order == 6 &&
        got.order_reason.empty(), "order 5 is fitted when insisted on");

    // The same frame with no distortion fitted.
    Solve_options linear;
    linear.distortion_order = 1;
    got = solve_plate(f.sources, f.stars, k_width, k_height, hint, linear);
    test::check(!got.solved &&
        got.reason.find("the solution is refused") != std::string::npos &&
        got.reason.find("no transformation") == std::string::npos &&
        got.reason.find("scatter") != std::string::npos &&
        got.reason.find("no distortion was fitted") != std::string::npos,
        "distorted, linear: refused for its scatter: " + got.reason);
    test::check_eq(got.candidates_tried, 1,
        "distorted, linear: the search stops at the refused solution");
    linear.max_unexplained_pixels = 10.0;
    got = solve_plate(f.sources, f.stars, k_width, k_height, hint, linear);
    test::check(got.solved && got.unexplained_arcsec > 0.3 &&
        error_at(f, got, 0.0, 0.0) > 2.0,
        "distorted, linear: when let through, the corners are far off: " +
        std::to_string(got.unexplained_arcsec) + " unexplained, corner " +
        std::to_string(error_at(f, got, 0.0, 0.0)) + " " + got.reason);
}

// A crowded field in which every one of the 300 brightest sources is
// saturated: the first test of a transformation must reach down to clean
// ones, or it has nothing to fit.
void
test_saturated_brightest()
{
    Solve_hint hint;
    synth::Frame_options crowded;
    crowded.saturated = 450;
    const Field f = make_field(71, 120.0, 31.5, 37.0, false, 0.1, hint, 0.0,
        crowded);
    const Plate_solution got = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, Solve_options());
    test::check(got.solved, "brightest all saturated: solved (" +
        got.reason + ")");
    if (!got.solved) {
        return;
    }
    // With its best stars lost the fit is looser, and says so.
    const double error = error_at(f, got, 0.0, 0.0);
    test::check(error < 0.2 && error < 5.0 * std::sqrt(2.0) *
        solution_sigma_arcsec(got, 0.0, 0.0),
        "brightest all saturated: the corner within what the solution "
        "allows itself, got " + std::to_string(error));
    test::check(got.stars_used > 150 && got.mirrored == false,
        "brightest all saturated: fitted to " +
        std::to_string(got.stars_used) + " fainter stars");
    test::check(got.solved && got.bright_tried == 300,
        "the share of bright sources on a star is still of the 300 "
        "brightest");
}

// The order falls when the stars cannot hold the polynomial, and the
// solution says why.
void
test_order_lowered()
{
    Solve_hint hint;
    synth::Frame_options shallow;
    shallow.faintest = 15.6;        // some dozens of stars
    shallow.false_sources = 10;
    shallow.saturated = 2;
    const Field f = make_field(61, 120.0, 31.5, 37.0, false, 0.05, hint, 0.0,
        shallow);
    Solve_options options;
    options.distortion_order = 5;
    options.order_by_evidence = false;
    const Plate_solution got = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, options);
    test::check(got.solved, "few stars: solved (" + got.reason + ")");
    test::check(got.solved && got.order_asked == 5 && got.order_used < 5 &&
        got.stars_used < 5 * poly_terms(5) &&
        got.stars_used >= 5 * poly_terms(got.order_used) &&
        got.order_reason.find("too few") != std::string::npos,
        "few stars: order " + std::to_string(got.order_used) + " with " +
        std::to_string(got.stars_used) + " stars: " + got.order_reason);

    // Stars in the left third of the frame only.
    Solve_hint side_hint;
    Field side = make_field(62, 120.0, 31.5, 37.0, false, 0.05, side_hint);
    std::vector<Source> left;
    for (const Source &s : side.sources) {
        if (s.x < k_width / 3.0) {
            left.push_back(s);
        }
    }
    Solve_options fixed;
    fixed.order_by_evidence = false;
    const Plate_solution half = solve_plate(left, side.stars, k_width,
        k_height, side_hint, fixed);
    test::check(half.solved && half.order_used == 1 &&
        half.order_reason.find("3 of the frame's 9 parts") !=
        std::string::npos, "stars on one side: no distortion fitted: " +
        half.reason + half.order_reason);
}

// The solver must refuse a hint with no scale, a scale outside the
// tolerance, a wrong rotation or orientation, another field's stars, too
// few sources or stars, sources none of which was measured, a fitted scale
// just past the tolerance, and too few bright sources on a star.
void
test_refuses()
{
    Solve_hint hint;
    const Field f = make_field(21, 120.0, 31.5, 37.0, false, 0.15, hint);
    const Solve_options options;

    Solve_hint no_scale = hint;
    no_scale.scale_arcsec = 0.0;
    Plate_solution got = solve_plate(f.sources, f.stars, k_width, k_height,
        no_scale, options);
    test::check(!got.solved && got.reason.find("scale") != std::string::npos,
        "no pixel scale: " + got.reason);

    Solve_hint wrong_scale = hint;
    wrong_scale.scale_arcsec = 1.2 * 1.10;
    got = solve_plate(f.sources, f.stars, k_width, k_height, wrong_scale,
        options);
    test::check(!got.solved && !got.reason.empty(),
        "a scale 10% off is outside the tolerance: " + got.reason);
    wrong_scale.scale_tolerance = 0.12;
    got = solve_plate(f.sources, f.stars, k_width, k_height, wrong_scale,
        options);
    test::check(got.solved, "and inside a wider one");

    Solve_hint turned = hint;
    turned.rotation_deg = 120.0;
    got = solve_plate(f.sources, f.stars, k_width, k_height, turned, options);
    test::check(!got.solved, "a rotation that is not the frame's");
    Solve_hint mirror = hint;
    mirror.mirrored = true;
    got = solve_plate(f.sources, f.stars, k_width, k_height, mirror, options);
    test::check(!got.solved, "an orientation that is not the frame's");

    // The stars of another part of the sky.
    Solve_hint elsewhere;
    const Field other =
        make_field(22, 200.0, -10.0, 37.0, false, 0.0, elsewhere);
    got = solve_plate(f.sources, other.stars, k_width, k_height, elsewhere,
        options);
    test::check(!got.solved && !got.reason.empty() &&
        got.residuals.empty(), "another field: " + got.reason);

    const std::vector<Source> few(f.sources.begin(), f.sources.begin() + 8);
    got = solve_plate(few, f.stars, k_width, k_height, hint, options);
    test::check(!got.solved &&
        got.reason.find("sources") != std::string::npos,
        "8 sources: " + got.reason);
    const std::vector<Reference_star> few_stars(f.stars.begin(),
        f.stars.begin() + 5);
    got = solve_plate(f.sources, few_stars, k_width, k_height, hint,
        options);
    test::check(!got.solved &&
        got.reason.find("catalog") != std::string::npos,
        "5 stars: " + got.reason);
    got = solve_plate({}, {}, k_width, k_height, hint, options);
    test::check(!got.solved, "nothing at all");

    // Sources that could not be measured take no part.
    std::vector<Source> unmeasured = f.sources;
    for (Source &s : unmeasured) {
        s.flags |= k_src_not_measured;
    }
    got = solve_plate(unmeasured, f.stars, k_width, k_height, hint, options);
    test::check(!got.solved, "no source measured");

    // A fitted scale past the tolerance is refused even when triangles
    // near its edge found the frame. The truth is 1.48% under the guess.
    Solve_hint tight = hint;
    tight.scale_tolerance = 0.0144;
    got = solve_plate(f.sources, f.stars, k_width, k_height, tight, options);
    test::check(!got.solved, "a scale just past the tolerance: " +
        got.reason);
    tight.scale_tolerance = 0.0152;
    got = solve_plate(f.sources, f.stars, k_width, k_height, tight, options);
    test::check(got.solved, "and just within it (" + got.reason + ")");

    // Bright sources that are on no star.
    Solve_options strict;
    strict.min_bright_share = 0.99;
    got = solve_plate(f.sources, f.stars, k_width, k_height, hint, strict);
    test::check(!got.solved &&
        got.reason.find("brightest") != std::string::npos,
        "too few bright sources on a star: " + got.reason);
}

// Stars the catalog marks as doubtful are matched and reported but kept
// out of the fit, and a field of noise alone is not solved.
void
test_flags()
{
    Solve_hint hint;
    Field f = make_field(31, 120.0, 31.5, 37.0, false, 0.05, hint);
    for (std::size_t i = 0; i < f.stars.size(); i += 3) {
        f.stars[i].flags |= k_ref_poor_fit;
    }
    const Plate_solution got = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, Solve_options());
    test::check(got.solved, "a third of the stars doubtful: solved");
    bool fitted_doubtful = false;
    int doubtful = 0;
    for (const Star_residual &r : got.residuals) {
        const bool poor = (f.stars[static_cast<std::size_t>(r.star)].flags &
            k_ref_poor_fit) != 0;
        doubtful += poor;
        fitted_doubtful = fitted_doubtful || (poor && r.used);
    }
    test::check(doubtful > 100 && !fitted_doubtful,
        "doubtful stars are matched and not fitted");

    std::mt19937 rng(32);
    synth::Frame_options noise;
    noise.faintest = 0.0;           // no star detected
    noise.false_sources = 800;
    const std::vector<Source> junk = synth::make_sources(rng, f.stars, f.wcs,
        k_width, k_height, noise);
    const Plate_solution none = solve_plate(junk, f.stars, k_width, k_height,
        hint, Solve_options());
    test::check(!none.solved, "noise alone: " + none.reason);
}

// Errors the sources do not own up to are found and reported: here every
// position is off by 0.3 arcsecond more than its uncertainty says.
void
test_unexplained()
{
    Solve_hint hint;
    Field f = make_field(41, 120.0, 31.5, 37.0, false, 0.05, hint);
    const Plate_solution told = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, Solve_options());
    test::check(told.solved && told.unexplained_arcsec < 0.08,
        "uncertainties that are right leave little unexplained, got " +
        std::to_string(told.unexplained_arcsec));

    std::mt19937 rng(42);
    std::normal_distribution<double> extra(0.0, 0.25);    // pixels
    for (Source &s : f.sources) {
        s.x += extra(rng);
        s.y += extra(rng);
    }
    const Plate_solution refused = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, Solve_options());
    test::check(!refused.solved &&
        refused.reason.find("scatter") != std::string::npos,
        "a quarter pixel of unowned error is refused: " + refused.reason);
    // A solution confirmed as the frame's and refused ends the search: no
    // other transformation is tried after it.
    test::check_eq(refused.candidates_tried, 1,
        "after a confirmed solution is refused, no other candidate is "
        "tried");
    Solve_options lenient;
    lenient.max_unexplained_pixels = 0.5;
    const Plate_solution got = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, lenient);
    test::check(got.solved && got.unexplained_arcsec > 0.26 &&
        got.unexplained_arcsec < 0.34,
        "0.3 arcsecond of unowned error is found, got " +
        std::to_string(got.unexplained_arcsec));
    test::check(got.solved && got.stars_matched > 0.9 * told.stars_matched,
        "and the stars are still matched");
    test::check(got.solved && std::fabs(got.match_radius_arcsec -
        3.0 * got.unexplained_arcsec) < 1e-9,
        "the radius for a perfect source follows it");
}

}  // namespace

// Runs the plate solution tests on invented fields: unexplained error, plain
// and distorted fields, saturated bright stars, a lowered order, refusals
// and flags.
int
main()
{
    test_unexplained();
    test_solves();
    test_distortion();
    test_saturated_brightest();
    test_order_lowered();
    test_refuses();
    test_flags();
    return test::test_result();
}
