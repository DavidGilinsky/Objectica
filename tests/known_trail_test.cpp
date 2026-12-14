// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/known_trail_test.cpp
// Purpose:       Tests of measuring an object of known motion as a trail:
//                the trail's geometry through a plate solution, the fit on
//                synthetic trails of known place, and the uncertainty on
//                the sky.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The reference is known truth: tests/synth_frame.hpp draws each trail at
// a stated place with stated noise, and shares no code with the fit. The
// claim under test is the one made of real frames: fitted as a trail of
// the right length and direction, a faint moving object's position errs by
// what the fit says it does, along the motion as well as across; fitted as
// a star it errs by more than claimed along the motion.
#include <cmath>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "background.hpp"
#include "bayer.hpp"
#include "detection.hpp"
#include "find.hpp"
#include "fit.hpp"
#include "known_trail.hpp"
#include "projection.hpp"
#include "psf_field.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

constexpr double k_deg = 3.14159265358979323846 / 180.0;

// A solution with north `turn` degrees from +y toward +x, `scale`
// arcseconds a pixel, and east toward -x unless mirrored.
Sky_wcs
solution(double ra, double dec, double scale, double turn, bool mirrored)
{
    Sky_wcs wcs;
    wcs.linear.crval_ra = ra;
    wcs.linear.crval_dec = dec;
    wcs.linear.crpix_x = 400.0;
    wcs.linear.crpix_y = 300.0;
    const double s = scale / 3600.0;
    const double c = std::cos(turn * k_deg);
    const double n = std::sin(turn * k_deg);
    const double flip = mirrored ? 1.0 : -1.0;
    // xi (east) and eta (north) per pixel of x and of y.
    wcs.linear.cd11 = flip * s * c;
    wcs.linear.cd12 = flip * -s * n;
    wcs.linear.cd21 = s * n;
    wcs.linear.cd22 = s * c;
    return wcs;
}

// trail_on_frame gives a motion's length in pixels and its angle from +x: east
// toward -x on a plain frame and toward +x on a mirrored one, north toward +y,
// and turned with a turned frame away from the reference pixel. No motion gives
// no length and a negative length is refused.
void
test_geometry()
{
    // North up, east left, 0.6 arcsecond a pixel: motion toward the east
    // (position angle 90) runs toward -x, toward the north along +y.
    const Sky_wcs plain = solution(80.0, 25.0, 0.6, 0.0, false);
    Trail_on_frame t = trail_on_frame(plain, 80.0, 25.0, 90.0, 6.0);
    test::check(t.ok && std::fabs(t.length_px - 10.0) < 1e-4 &&
        std::fabs(std::fabs(t.angle_deg) - 180.0) < 1e-3,
        "6 arcseconds eastward is 10 pixels toward -x");
    t = trail_on_frame(plain, 80.0, 25.0, 0.0, 3.0);
    test::check(t.ok && std::fabs(t.length_px - 5.0) < 1e-4 &&
        std::fabs(t.angle_deg - 90.0) < 1e-3,
        "3 arcseconds northward is 5 pixels toward +y");
    t = trail_on_frame(plain, 80.0, 25.0, 45.0, 6.0);
    test::check(t.ok && std::fabs(t.angle_deg - 135.0) < 1e-3,
        "north-east is up and to the left");
    // Mirrored, east runs toward +x.
    t = trail_on_frame(solution(80.0, 25.0, 0.6, 0.0, true), 80.0, 25.0,
        90.0, 6.0);
    test::check(t.ok && std::fabs(t.angle_deg) < 1e-3,
        "a mirrored frame turns east to +x");
    // Turned 30 degrees, and away from the reference pixel and near the
    // pole, the length holds and the angle turns with the frame.
    const Sky_wcs turned = solution(200.0, 70.0, 0.6, 30.0, false);
    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(turned, 650.0, 120.0, ra, dec);
    t = trail_on_frame(turned, ra, dec, 0.0, 6.0);
    // North is 30 degrees from +y toward +x: 60 degrees from +x. The
    // meridians converge by under 0.1 degree this far from the middle.
    test::check(t.ok && std::fabs(t.length_px - 10.0) < 1e-3 &&
        std::fabs(t.angle_deg - 60.0) < 0.2,
        "a turned frame turns the trail");
    test::check(trail_on_frame(plain, 80.0, 25.0, 90.0, 0.0).length_px ==
        0.0, "no motion, no length");
    test::check(!trail_on_frame(plain, 80.0, 25.0, 90.0, -1.0).ok,
        "a negative length is refused");
}

// fit_on_sky turns a fit's pixel uncertainties into variances in right
// ascension and declination in arcseconds: scaled on a plain frame, exchanged
// by a quarter turn, with the correlation between x and y carried, and with
// right ascension's still on the sky near the pole. exchange_fit_part swaps the
// fit's part of a total and keeps the rest, taking a rest that would be
// negative as 0.
void
test_on_sky()
{
    // East along -x, north along +y: sigma_x is the uncertainty in right
    // ascension and sigma_y in declination, times the scale.
    const Sky_wcs plain = solution(80.0, 25.0, 0.6, 0.0, false);
    Fit_on_sky s = fit_on_sky(plain, 420.0, 310.0, 0.5, 0.2, 0.0);
    test::check(std::fabs(std::sqrt(s.var_ra) - 0.30) < 1e-4 &&
        std::fabs(std::sqrt(s.var_dec) - 0.12) < 1e-4,
        "pixel uncertainties become arcseconds on each axis");
    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(plain, 420.0, 310.0, ra, dec);
    test::check(s.ra_deg == ra && s.dec_deg == dec,
        "the place is the solution's");
    // Turned 90 degrees the 2 exchange.
    s = fit_on_sky(solution(80.0, 25.0, 0.6, 90.0, false), 420.0, 310.0,
        0.5, 0.2, 0.0);
    test::check(std::fabs(std::sqrt(s.var_ra) - 0.12) < 1e-4 &&
        std::fabs(std::sqrt(s.var_dec) - 0.30) < 1e-4,
        "a quarter turn exchanges them");
    // Turned 45 degrees with x and y fully correlated along the line
    // x = y, the error lies along 1 sky axis only. North is toward
    // (+x, +y) there, so all of it is in declination.
    s = fit_on_sky(solution(80.0, 25.0, 0.6, 45.0, false), 420.0, 310.0,
        0.5, 0.5, 1.0);
    test::check(std::sqrt(s.var_ra) < 1e-3 &&
        std::fabs(std::sqrt(s.var_dec) - 0.6 * 0.5 * std::sqrt(2.0)) < 1e-3,
        "the correlation between x and y is carried");
    // Near the pole right ascension's variance is still on the sky.
    s = fit_on_sky(solution(10.0, 85.0, 0.6, 0.0, false), 430.0, 320.0,
        0.5, 0.2, 0.0);
    test::check(std::fabs(std::sqrt(s.var_ra) - 0.30) < 2e-3,
        "right ascension's uncertainty has the cosine of declination in "
        "it");

    // Exchanging the fit's part of a total.
    const double total = std::sqrt(1.5 * 1.5 * 0.04 + 0.01);
    test::check(std::fabs(exchange_fit_part(total, 1.5, 0.04, 0.09) -
        std::sqrt(1.5 * 1.5 * 0.09 + 0.01)) < 1e-12,
        "the fit's part exchanged, the rest kept");
    test::check(std::fabs(exchange_fit_part(0.1, 1.0, 0.04, 0.09) - 0.3) <
        1e-12, "a rest that would be negative is taken as 0");
    test::check(std::fabs(exchange_fit_part(total, 1.5, 0.04, 0.04) -
        total) < 1e-12, "the same part back gives the same total");
}

struct Scatter {
    double ratio_along = 0.0;   // rms of (error / claimed)
    double ratio_across = 0.0;
    double rms_along = 0.0;     // pixels
    double rms_across = 0.0;
    double claimed_along = 0.0; // mean, pixels
    double mean_along = 0.0;
    int fitted = 0;
};

// Many faint trails of 1 length and direction, each fitted as a trail of
// `fit_length`. Grid stars give the frame its star shape.
Scatter
trial(double length, double angle, double fit_length, std::uint64_t seed)
{
    synth::Options options;
    options.width = 1500;
    options.height = 1500;
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> shift(-0.5, 0.5);
    std::vector<synth::Star> all;
    for (int j = 0; j < 8; ++j) {
        for (int i = 0; i < 8; ++i) {
            synth::Star star;
            star.x = 60.0 + 190.0 * i + shift(rng);
            star.y = 60.0 + 190.0 * j + shift(rng);
            star.flux = 4.0e5;
            all.push_back(star);
        }
    }
    std::vector<synth::Star> trails;
    for (int j = 0; j < 14; ++j) {
        for (int i = 0; i < 14; ++i) {
            synth::Star trail;
            trail.x = 120.0 + 95.0 * i + shift(rng);
            trail.y = 150.0 + 95.0 * j + shift(rng);
            if (std::fmod(trail.x - 60.0 + 30.0, 190.0) < 60.0 &&
                std::fmod(trail.y - 60.0 + 30.0, 190.0) < 60.0) {
                continue;       // too near a grid star
            }
            trail.flux = 9000.0;
            trail.trail_length = length;
            trail.trail_angle_deg = angle;
            trails.push_back(trail);
        }
    }
    all.insert(all.end(), trails.begin(), trails.end());
    const Image frame = synth::make_frame(options, all);
    const std::optional<Cfa_layout> layout =
        make_cfa_layout("RGGB", 0, 0, false, options.height);
    const Detection_image detection =
        make_detection_image(frame, &*layout, nullptr, 65535.0f);
    const Background background =
        estimate_background(detection.image, &detection.flags, {});
    const Find_result found = find_sources(detection, background, {});
    const Frame_view view = make_frame_view(frame, &*layout, nullptr,
        65535.0f, detection, background, options.gain);
    const Psf_field psf = measure_psf(view, found.sources, {});

    Scatter out;
    const double ux = std::cos(angle * k_deg);
    const double uy = std::sin(angle * k_deg);
    double sum_along = 0.0;
    for (const synth::Star &t : trails) {
        // Started a little off, as a found source is.
        const Fit_result fit = fit_known_trail(view, psf, t.x + 0.4,
            t.y - 0.3, t.flux, fit_length, angle);
        if (!fit.ok()) {
            continue;
        }
        const double dx = fit.x - t.x;
        const double dy = fit.y - t.y;
        const double along = dx * ux + dy * uy;
        const double across = -dx * uy + dy * ux;
        const double cxy = fit.rho * fit.sigma_x * fit.sigma_y;
        const double s_along = std::sqrt(ux * ux * fit.sigma_x *
            fit.sigma_x + uy * uy * fit.sigma_y * fit.sigma_y +
            2.0 * ux * uy * cxy);
        const double s_across = std::sqrt(uy * uy * fit.sigma_x *
            fit.sigma_x + ux * ux * fit.sigma_y * fit.sigma_y -
            2.0 * ux * uy * cxy);
        out.ratio_along += along * along / (s_along * s_along);
        out.ratio_across += across * across / (s_across * s_across);
        out.rms_along += along * along;
        out.rms_across += across * across;
        out.claimed_along += s_along;
        sum_along += along;
        ++out.fitted;
    }
    const double n = std::max(out.fitted, 1);
    out.ratio_along = std::sqrt(out.ratio_along / n);
    out.ratio_across = std::sqrt(out.ratio_across / n);
    out.rms_along = std::sqrt(out.rms_along / n);
    out.rms_across = std::sqrt(out.rms_across / n);
    out.claimed_along /= n;
    out.mean_along = sum_along / n;
    return out;
}

// Faint trails 11 pixels long fitted as trails of that length err along and
// across the motion by what the fit claims, without bias. Fitted as stars they
// err by over 1.4 times the claim along the motion, and fitted with twice the
// length their positions are worse. Unmoving sources fitted with no trail err
// as claimed.
void
test_fit()
{
    // Trails 2 star widths long (11 pixels) at 30 degrees, about 150 of
    // them, each of 9000 units: a peak a few times the noise.
    const Scatter as_trail = trial(11.0, 30.0, 11.0, 5);
    const Scatter as_star = trial(11.0, 30.0, 0.0, 5);
    std::printf("as a trail: %d fitted, ratio along %.2f across %.2f, rms "
        "along %.3f across %.3f px, claimed along %.3f, mean along %+.3f\n",
        as_trail.fitted, as_trail.ratio_along, as_trail.ratio_across,
        as_trail.rms_along, as_trail.rms_across, as_trail.claimed_along,
        as_trail.mean_along);
    std::printf("as a star:  %d fitted, ratio along %.2f across %.2f, rms "
        "along %.3f across %.3f px, claimed along %.3f, mean along %+.3f\n",
        as_star.fitted, as_star.ratio_along, as_star.ratio_across,
        as_star.rms_along, as_star.rms_across, as_star.claimed_along,
        as_star.mean_along);
    test::check(as_trail.fitted >= 120, "nearly every trail is fitted");
    // With about 150 trails the ratio's own uncertainty is 6%.
    test::check(as_trail.ratio_along > 0.8 && as_trail.ratio_along < 1.2,
        "as a trail, the errors along the motion are what the fit claims");
    test::check(as_trail.ratio_across > 0.8 && as_trail.ratio_across < 1.2,
        "and across it");
    test::check(std::fabs(as_trail.mean_along) <
        4.0 * as_trail.rms_along / std::sqrt(1.0 * as_trail.fitted),
        "the middle of the trail is found without bias");
    // The fault this unit exists to mend.
    test::check(as_star.ratio_along > 1.4,
        "as a star, the errors along the motion exceed the claim");
    test::check(as_star.ratio_across < 1.3,
        "while across the motion the star fit's claim about holds");
    test::check(as_trail.rms_along < as_star.rms_along,
        "and the trail fit's positions are the better along the motion");

    // A trail fitted with twice its length is worse than with its own: the
    // length matters, and must come from the orbit.
    const Scatter too_long = trial(11.0, 30.0, 22.0, 5);
    test::check(too_long.rms_along > as_trail.rms_along,
        "the wrong length gives worse positions than the right one");

    // A length of 0 is the star fit: an object that did not move.
    const Scatter still = trial(0.0, 0.0, 0.0, 9);
    test::check(still.fitted >= 120 && still.ratio_along > 0.8 &&
        still.ratio_along < 1.2 && still.ratio_across > 0.8 &&
        still.ratio_across < 1.2,
        "an unmoving source fitted with no trail errs as claimed");
}

}  // namespace

// Runs the tests of a trail's geometry, of a fit's uncertainty on the sky, and
// of the fit on synthetic frames. Takes no arguments.
int
main()
{
    test_geometry();
    test_on_sky();
    test_fit();
    return test::test_result();
}
