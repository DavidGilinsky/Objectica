// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/fit_test.cpp
// Purpose:       Tests the profile fit on synthetic stars whose position,
//                flux and shape are known: no bias, scatter equal to the
//                uncertainty the fit claims, the shape recovered, bad and
//                saturated pixels left out, and the failures reported.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "background.hpp"
#include "detection.hpp"
#include "fit.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// A frame and everything the fits need of it, kept alive together.
struct Scene {
    synth::Options options;
    std::vector<synth::Star> stars;
    Image frame;
    std::optional<Cfa_layout> layout;
    std::vector<std::uint8_t> bad;
    Detection_image detection;
    Background background;

    // The view the fits read through, with saturation at 65535 and the gain
    // given in electrons per ADU (0 for unknown).
    Frame_view
    view(double electrons_per_adu) const
    {
        return make_frame_view(frame, layout ? &*layout : nullptr,
            bad.empty() ? nullptr : &bad, 65535.0f, detection, background,
            electrons_per_adu);
    }
};

// 100 stars on a grid, each moved by up to a pixel, all of one flux and
// shape: 5.5 pixels wide, elongated by 1.2 at 30 degrees, exponent 3.5.
void
build(Scene &s, bool mosaic, double flux)
{
    s.options.width = 1024;
    s.options.height = 1024;
    s.options.mosaic = mosaic;
    s.options.beta = 3.5;
    std::mt19937_64 rng(11);
    std::uniform_real_distribution<double> shift(-1.0, 1.0);
    for (int j = 0; j < 10; ++j) {
        for (int i = 0; i < 10; ++i) {
            synth::Star star;
            star.x = 60.0 + 100.0 * i + shift(rng);
            star.y = 60.0 + 100.0 * j + shift(rng);
            star.flux = flux;
            star.elongation = 1.2;
            star.angle_deg = 30.0;
            s.stars.push_back(star);
        }
    }
    s.frame = synth::make_frame(s.options, s.stars);
}

// Makes the layout (for a mosaic), the detection image and the background from
// the scene's frame and bad pixel map.
void
prepare(Scene &s)
{
    if (s.options.mosaic) {
        s.layout = make_cfa_layout("RGGB", 0, 0, false, s.options.height);
    }
    s.detection = make_detection_image(s.frame,
        s.layout ? &*s.layout : nullptr, s.bad.empty() ? nullptr : &s.bad,
        65535.0f);
    s.background =
        estimate_background(s.detection.image, &s.detection.flags, {});
}

// The shape build() draws its stars with, as a Moffat shape.
Shape
true_shape()
{
    return make_shape(Profile_family::Moffat, 5.5, 1.2, 30.0, 3.5);
}

struct Tally {
    int ok = 0;
    double mean_dx = 0.0;
    double mean_dy = 0.0;
    double rms = 0.0;          // of the position error, per axis
    double z = 0.0;            // rms of error over claimed uncertainty
    double chi2 = 0.0;         // mean reduced
    double flux_ratio = 0.0;   // mean of fitted over true
    double flux_z = 0.0;
    double sigma = 0.0;        // mean claimed, per axis
    Shape_description shape;   // mean
    double beta = 0.0;
};

// Fits every star of the scene from a start 0.4 and 0.3 pixel off with 0.7 of
// its flux and the starting shape given, and gathers over the fits that
// succeed: mean and rms position error in pixels, error over claimed
// uncertainty, chi2, flux ratio and the mean shape.
Tally
fit_all(const Scene &s, const Frame_view &view, const Fit_options &options,
    const Shape &start_shape)
{
    Tally t;
    double sq = 0.0;
    double zz = 0.0;
    double fz = 0.0;
    for (const synth::Star &star : s.stars) {
        Fit_start start;
        // Off by what source finding typically is, and with a poor flux.
        start.x = star.x + 0.4;
        start.y = star.y - 0.3;
        start.flux = 0.7 * star.flux;
        start.shape = start_shape;
        const Fit_result r = fit_source(view, start, options);
        if (!r.ok()) {
            continue;
        }
        ++t.ok;
        const double dx = r.x - star.x;
        const double dy = r.y - star.y;
        t.mean_dx += dx;
        t.mean_dy += dy;
        sq += dx * dx + dy * dy;
        zz += dx * dx / (r.sigma_x * r.sigma_x) +
            dy * dy / (r.sigma_y * r.sigma_y);
        t.chi2 += r.reduced_chi2();
        t.flux_ratio += r.flux / star.flux;
        fz += std::pow((r.flux - star.flux) / r.sigma_flux, 2);
        t.sigma += 0.5 * (r.sigma_x + r.sigma_y);
        const Shape_description d = describe_shape(options.family, r.shape);
        t.shape.fwhm_major += d.fwhm_major;
        t.shape.elongation += d.elongation;
        t.shape.angle_deg += d.angle_deg;
        t.beta += r.shape.beta;
    }
    if (t.ok > 0) {
        const double n = t.ok;
        t.mean_dx /= n;
        t.mean_dy /= n;
        t.rms = std::sqrt(sq / (2.0 * n));
        t.z = std::sqrt(zz / (2.0 * n));
        t.chi2 /= n;
        t.flux_ratio /= n;
        t.flux_z = std::sqrt(fz / n);
        t.sigma /= n;
        t.shape.fwhm_major /= n;
        t.shape.elongation /= n;
        t.shape.angle_deg /= n;
        t.beta /= n;
    }
    return t;
}

// With the shape known, position and flux come back without bias, and they
// scatter by what the fit says they should. Checked faint and bright, on a
// mosaic and on a monochrome frame.
void
test_fixed_shape(bool mosaic, double flux)
{
    Scene s;
    build(s, mosaic, flux);
    prepare(s);
    const Frame_view view = s.view(s.options.gain);
    Fit_options options;
    const Tally t = fit_all(s, view, options, true_shape());
    const std::string what = std::string(mosaic ? "mosaic" : "monochrome") +
        ", flux " + std::to_string(static_cast<long>(flux)) + ": ";
    test::check_eq(t.ok, 100, what + "all 100 fitted");
    // The mean of 100 errors should lie within 3 of its own standard
    // errors of zero.
    const double allowed = 3.0 * t.rms / 10.0;
    test::check(std::fabs(t.mean_dx) < allowed &&
        std::fabs(t.mean_dy) < allowed, what + "no bias: mean error " +
        std::to_string(t.mean_dx) + ", " + std::to_string(t.mean_dy) +
        " against " + std::to_string(allowed));
    test::check(t.z > 0.85 && t.z < 1.2, what + "scatter over claimed "
        "uncertainty is 1 within 0.85 to 1.2, got " + std::to_string(t.z));
    test::check(t.chi2 > 0.9 && t.chi2 < 1.1, what + "chi2 per pixel near "
        "1, got " + std::to_string(t.chi2));
    test::check(std::fabs(t.flux_ratio - 1.0) < 0.01, what + "flux within "
        "1%, got ratio " + std::to_string(t.flux_ratio));
    test::check(t.flux_z > 0.8 && t.flux_z < 1.25, what + "flux error "
        "over claimed is near 1, got " + std::to_string(t.flux_z));
}

// With the shape free, a bright star gives its own width, elongation,
// orientation and exponent, from a round first guess.
void
test_free_shape()
{
    Scene s;
    build(s, true, 1.0e6);
    prepare(s);
    const Frame_view view = s.view(s.options.gain);
    Fit_options options;
    options.free = k_free_position | k_free_flux | k_free_background |
        k_free_shape | k_free_beta;
    const Shape guess = make_shape(Profile_family::Moffat, 5.0, 1.0, 0.0, 3.0);
    const Tally t = fit_all(s, view, options, guess);
    test::check_eq(t.ok, 100, "free shape: all 100 fitted");
    test::check(std::fabs(t.shape.fwhm_major - 5.5) < 0.02,
        "free shape: width 5.5, got " + std::to_string(t.shape.fwhm_major));
    test::check(std::fabs(t.shape.elongation - 1.2) < 0.01,
        "free shape: elongation 1.2, got " +
        std::to_string(t.shape.elongation));
    test::check(std::fabs(t.shape.angle_deg - 30.0) < 1.0,
        "free shape: angle 30, got " + std::to_string(t.shape.angle_deg));
    test::check(std::fabs(t.beta - 3.5) < 0.1,
        "free shape: exponent 3.5, got " + std::to_string(t.beta));
    test::check(t.z > 0.85 && t.z < 1.2, "free shape: positions scatter by "
        "what is claimed, got " + std::to_string(t.z));
}

// A Gaussian fitted to a star that is not one still finds its center,
// because both are symmetric about it.
void
test_wrong_family()
{
    Scene s;
    build(s, true, 1.0e6);
    prepare(s);
    const Frame_view view = s.view(s.options.gain);
    Fit_options options;
    options.family = Profile_family::Gaussian;
    options.free = k_free_position | k_free_flux | k_free_background |
        k_free_shape;
    const Shape guess =
        make_shape(Profile_family::Gaussian, 5.0, 1.0, 0.0, 3.0);
    const Tally t = fit_all(s, view, options, guess);
    test::check_eq(t.ok, 100, "Gaussian on a Moffat star: all fitted");
    test::check(t.rms < 0.03, "Gaussian on a Moffat star: positions within "
        "0.03 pixel rms, got " + std::to_string(t.rms));
    test::check(t.chi2 > 1.5, "Gaussian on a Moffat star: chi2 shows the "
        "model is wrong, got " + std::to_string(t.chi2));
}

// Repaired pixels in the middle of a star are left out, and the position
// stays unbiased.
void
test_bad_pixels_left_out()
{
    Scene s;
    build(s, true, 1.0e5);
    s.bad.assign(s.frame.pixels.size(), 0);
    for (const synth::Star &star : s.stars) {
        const long cx = std::lround(star.x);
        const long cy = std::lround(star.y);
        for (long dy = -1; dy <= 1; ++dy) {
            for (long dx = 0; dx <= 2; ++dx) {
                const std::size_t at = static_cast<std::size_t>(
                    (cy + dy) * s.options.width + cx + dx);
                s.bad[at] = 1;
                s.frame.pixels[at] = 0.0f;    // wrong on purpose
            }
        }
    }
    prepare(s);
    const Frame_view view = s.view(s.options.gain);
    Fit_options options;
    int excluded = 0;
    for (const synth::Star &star : s.stars) {
        Fit_start start;
        start.x = star.x;
        start.y = star.y;
        start.flux = star.flux;
        start.shape = true_shape();
        excluded += fit_source(view, start, options).excluded;
    }
    const Tally t = fit_all(s, view, options, true_shape());
    test::check_eq(t.ok, 100, "bad pixels: all fitted");
    test::check(excluded >= 400, "bad pixels: 4 or 5 green pixels left out "
        "of each star, total " + std::to_string(excluded));
    const double allowed = 3.0 * t.rms / 10.0;
    test::check(std::fabs(t.mean_dx) < allowed &&
        std::fabs(t.mean_dy) < allowed, "bad pixels: no bias, mean error " +
        std::to_string(t.mean_dx) + ", " + std::to_string(t.mean_dy));
    test::check(t.z > 0.85 && t.z < 1.2, "bad pixels: scatter over claimed "
        "uncertainty near 1, got " + std::to_string(t.z));
}

// Without the gain a bright star's claimed uncertainty is smaller and its chi2
// larger. A star clipped at saturation is fitted from the pixels left, within
// 0.05 pixel and 2% in flux. A frame with every pixel bad reports too few
// pixels, empty sky with a free shape fails, and a starting shape that is not
// one is refused.
void
test_gain_and_failures()
{
    Scene s;
    build(s, true, 1.0e6);
    prepare(s);
    Fit_options options;
    Fit_start start;
    start.x = s.stars[0].x;
    start.y = s.stars[0].y;
    start.flux = s.stars[0].flux;
    start.shape = true_shape();

    // Without the gain the star's own noise is left out, so a bright
    // star's uncertainty comes out too small and chi2 too large.
    const Fit_result with = fit_source(s.view(s.options.gain), start, options);
    const Fit_result without = fit_source(s.view(0.0), start, options);
    test::check(with.ok() && without.ok(), "gain: both fits succeed");
    test::check(without.sigma_x < 0.7 * with.sigma_x,
        "gain unknown: claimed uncertainty is smaller");
    test::check(without.reduced_chi2() > 2.0 * with.reduced_chi2(),
        "gain unknown: chi2 is larger");

    // Saturated pixels are left out: clip the star, and it still fits.
    Scene clipped;
    build(clipped, true, 3.0e7);
    for (float &v : clipped.frame.pixels) {
        v = std::min(v, 65535.0f);
    }
    prepare(clipped);
    Fit_start bright = start;
    bright.x = clipped.stars[0].x + 0.3;
    bright.y = clipped.stars[0].y;
    bright.flux = 1.0e7;
    const Fit_result r =
        fit_source(clipped.view(clipped.options.gain), bright, options);
    test::check(r.ok() && r.excluded > 0, "saturated: fitted from the "
        "unsaturated pixels, " + std::to_string(r.excluded) + " left out");
    test::check(std::hypot(r.x - clipped.stars[0].x,
        r.y - clipped.stars[0].y) < 0.05, "saturated: position within 0.05 "
        "pixel");
    test::check(std::fabs(r.flux / 3.0e7 - 1.0) < 0.02,
        "saturated: flux within 2%, got ratio " +
        std::to_string(r.flux / 3.0e7));

    // Nothing usable.
    Scene blind;
    build(blind, true, 1.0e5);
    blind.bad.assign(blind.frame.pixels.size(), 1);
    blind.layout = make_cfa_layout("RGGB", 0, 0, false, blind.options.height);
    blind.background = s.background;
    blind.detection = s.detection;
    const Fit_result none =
        fit_source(blind.view(blind.options.gain), start, options);
    test::check(none.failure == Fit_failure::TooFewPixels,
        "no usable pixels: reported as too few");

    // Empty sky: nothing to fit a shape to.
    Fit_start empty = start;
    empty.x = 110.0;
    empty.y = 110.0;
    Fit_options free_shape;
    free_shape.free = k_free_position | k_free_flux | k_free_background |
        k_free_shape | k_free_beta;
    const Fit_result nothing =
        fit_source(s.view(s.options.gain), empty, free_shape);
    test::check(!nothing.ok(), std::string("empty sky: the fit fails (") +
        fit_failure_text(nothing.failure) + ")");

    bool threw = false;
    try {
        Fit_start wrong = start;
        wrong.shape.b = 5.0;
        fit_source(s.view(s.options.gain), wrong, options);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a starting shape that is not one is refused");
}

// A trailed source fitted directly: its length, direction, middle and flux
// come back from a start that is off in all of them.
void
test_trail()
{
    Scene s;
    s.options.width = 512;
    s.options.height = 512;
    s.options.beta = 3.5;
    for (int k = 0; k < 9; ++k) {
        synth::Star trail;
        trail.x = 80.3 + 120.0 * (k % 3);
        trail.y = 90.6 + 130.0 * (k / 3);
        trail.flux = 5.0e5;
        trail.trail_length = 15.0;
        trail.trail_angle_deg = 70.0;
        s.stars.push_back(trail);
    }
    s.frame = synth::make_frame(s.options, s.stars);
    prepare(s);
    const Frame_view view = s.view(s.options.gain);
    Fit_options options;
    options.free = k_free_position | k_free_flux | k_free_trail;
    int ok = 0;
    double zz = 0.0;
    for (const synth::Star &trail : s.stars) {
        Fit_start start;
        start.x = trail.x + 0.8;
        start.y = trail.y - 0.6;
        start.flux = 0.7 * trail.flux;
        start.shape = make_shape(Profile_family::Moffat, 5.5, 1.0, 0.0, 3.5);
        start.trail_length = 10.0;
        start.trail_angle_deg = 60.0;
        const Fit_result r = fit_source(view, start, options);
        if (!r.ok()) {
            continue;
        }
        ++ok;
        test::check(std::fabs(r.trail_length - 15.0) < 0.5,
            "trail: length 15, got " + std::to_string(r.trail_length));
        test::check(std::fabs(r.trail_angle_deg - 70.0) < 1.5,
            "trail: direction 70, got " + std::to_string(r.trail_angle_deg));
        test::check(std::fabs(r.flux / trail.flux - 1.0) < 0.02,
            "trail: flux within 2%");
        test::check(r.reduced_chi2() > 0.8 && r.reduced_chi2() < 1.2,
            "trail: chi2 per pixel near 1, got " +
            std::to_string(r.reduced_chi2()));
        zz += std::pow((r.x - trail.x) / r.sigma_x, 2) +
            std::pow((r.y - trail.y) / r.sigma_y, 2);
    }
    test::check_eq(ok, 9, "trail: all 9 fitted");
    const double z = std::sqrt(zz / (2.0 * std::max(ok, 1)));
    test::check(z < 2.0, "trail: the middle is within its claimed "
        "uncertainty, ratio " + std::to_string(z));

    bool threw = false;
    try {
        Fit_start wrong;
        wrong.x = 100.0;
        wrong.y = 100.0;
        wrong.flux = 1.0;
        wrong.shape = true_shape();
        wrong.trail_length = -1.0;
        fit_source(view, wrong, options);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "trail: a negative length is refused");
}

}  // namespace

// Runs the fit tests on synthetic frames: a trail, a fixed shape at 3 fluxes on
// a mosaic and 1 on a monochrome frame, a free shape, the wrong family, bad
// pixels, and the gain and failures. Takes no arguments.
int
main()
{
    test_trail();
    test_fixed_shape(true, 1.2e4);
    test_fixed_shape(true, 1.0e5);
    test_fixed_shape(true, 1.0e6);
    test_fixed_shape(false, 1.0e5);
    test_free_shape();
    test_wrong_family();
    test_bad_pixels_left_out();
    test_gain_and_failures();
    return test::test_result();
}
