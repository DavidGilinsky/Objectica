// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve_test.cpp
// Purpose:       Tests the plate solution on invented star fields of known
//                solution.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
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
    Linear_wcs wcs;
};

// A frame 1 degree by 0.67 at 1.2 arcseconds a pixel, and the stars of a
// cone about a guessed center that is `miss_deg` off.
Field
make_field(unsigned seed, double ra, double dec, double rotation,
    bool mirrored, double miss_deg, Solve_hint &hint)
{
    std::mt19937 rng(seed);
    Field f;
    f.wcs = synth::make_wcs(ra, dec, k_width, k_height, 1.2, rotation,
        mirrored);
    // A little shear, as a real camera has.
    f.wcs.cd12 *= 1.0008;
    f.wcs.cd21 *= 0.9995;
    tan_deproject(ra, dec, 0.6 * miss_deg, -0.8 * miss_deg, hint.ra_deg,
        hint.dec_deg);
    f.stars = synth::make_stars(rng, hint.ra_deg, hint.dec_deg, 0.95, 15000);
    f.sources = synth::make_sources(rng, f.stars, f.wcs, k_width, k_height,
        synth::Frame_options(), &f.truth);
    hint.scale_arcsec = 1.2 * 1.015;    // the nominal focal length is off
    hint.source = "test";
    return f;
}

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

void
check_solution(const std::string &label, const Field &f,
    const Plate_solution &got, double rotation, bool mirrored)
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
        double ra = 0.0;
        double dec = 0.0;
        double ra_true = 0.0;
        double dec_true = 0.0;
        pixel_to_sky(got.wcs, p[0], p[1], ra, dec);
        pixel_to_sky(f.wcs, p[0], p[1], ra_true, dec_true);
        worst = std::max(worst, 3600.0 *
            angular_separation_deg(ra, dec, ra_true, dec_true));
    }
    test::check(worst < 0.05, label + ": corners within 0.05 arcsecond, "
        "got " + std::to_string(worst));
    test::check(std::fabs(got.scale_arcsec - wcs_scale_arcsec(f.wcs)) <
        2.0e-5, label + ": scale");
    test::check(turn_between(got.rotation_deg, rotation) < 0.05,
        label + ": rotation");
    test::check(got.mirrored == mirrored, label + ": orientation");
    test::check(got.wcs.crpix_x == 0.5 * (k_width - 1) &&
        got.wcs.crpix_y == 0.5 * (k_height - 1),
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

void
test_solves()
{
    Solve_hint hint;
    const Field plain = make_field(11, 120.0, 31.5, 37.0, false, 0.15, hint);
    Plate_solution got = solve_plate(plain.sources, plain.stars, k_width,
        k_height, hint, Solve_options());
    check_solution("plain", plain, got, 37.0, false);
    test::check(got.solved && std::fabs(got.hint_offset_arcsec - 540.0) <
        2.0, "plain: the guess was 0.15 degree off");
    test::check(got.hint_source == "test", "plain: the guess is named");

    // Mirrored, turned past 180, near the pole and across 0 hours.
    Solve_hint polar;
    const Field far = make_field(12, 359.95, 80.0, -160.0, true, 0.1, polar);
    got = solve_plate(far.sources, far.stars, k_width, k_height, polar,
        Solve_options());
    check_solution("polar", far, got, -160.0, true);

    // What is known beforehand is used when right.
    Solve_hint knowing = hint;
    knowing.rotation_deg = 35.0;
    knowing.mirrored = false;
    got = solve_plate(plain.sources, plain.stars, k_width, k_height, knowing,
        Solve_options());
    check_solution("known rotation", plain, got, 37.0, false);
}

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
    const Plate_solution got = solve_plate(f.sources, f.stars, k_width,
        k_height, hint, Solve_options());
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

int
main()
{
    test_unexplained();
    test_solves();
    test_refuses();
    test_flags();
    return test::test_result();
}
