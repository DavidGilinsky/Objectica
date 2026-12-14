// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/psf_field_test.cpp
// Purpose:       Tests the frame's star profile description on a synthetic
//                frame whose star shape changes across the field in a known
//                way, and its behavior with few or no usable stars.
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
#include "find.hpp"
#include "fit.hpp"
#include "psf_field.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

constexpr long k_width = 2048;
constexpr long k_height = 1536;

// The star shape the synthetic frame has at a position: wider toward the
// right, and stretched away from the center, more so toward the corners.
synth::Star
star_at(double x, double y, double flux)
{
    const double u = 2.0 * x / (k_width - 1.0) - 1.0;
    const double v = 2.0 * y / (k_height - 1.0) - 1.0;
    synth::Star s;
    s.x = x;
    s.y = y;
    s.flux = flux;
    s.elongation = 1.0 + 0.15 * (u * u + v * v);
    s.fwhm = (5.0 + 0.5 * u) * std::sqrt(s.elongation);
    s.angle_deg = std::atan2(v, u) * 180.0 / 3.14159265358979323846;
    return s;
}

struct Scene {
    synth::Options options;
    std::vector<synth::Star> stars;
    Image frame;
    std::optional<Cfa_layout> layout;
    Detection_image detection;
    Background background;
    Find_result found;
};

// Fills the scene with a frame of across x down stars of flux 5e5 on a
// jittered grid, each of the shape star_at gives, and runs detection,
// background and source finding on it.
void
build(Scene &s, int across, int down)
{
    s.options.width = k_width;
    s.options.height = k_height;
    s.options.beta = 3.5;
    std::mt19937_64 rng(3);
    std::uniform_real_distribution<double> shift(-8.0, 8.0);
    for (int j = 0; j < down; ++j) {
        for (int i = 0; i < across; ++i) {
            const double x = 50.0 + (k_width - 100.0) * (i + 0.5) / across +
                shift(rng);
            const double y = 50.0 + (k_height - 100.0) * (j + 0.5) / down +
                shift(rng);
            s.stars.push_back(star_at(x, y, 5.0e5));
        }
    }
    s.frame = synth::make_frame(s.options, s.stars);
    s.layout = make_cfa_layout("RGGB", 0, 0, false, k_height);
    s.detection =
        make_detection_image(s.frame, &*s.layout, nullptr, 65535.0f);
    s.background =
        estimate_background(s.detection.image, &s.detection.flags, {});
    s.found = find_sources(s.detection, s.background, {});
}

// The largest difference between the description and the truth over a 5 x
// 5 grid of positions spanning the given fractions of the frame.
struct Error {
    double width = 0.0;
    double elongation = 0.0;
    double angle = 0.0;    // where the star is elongated enough to have one

    // The 3 errors as text, for a check's message.
    std::string
    text() const
    {
        return std::to_string(width) + ", " + std::to_string(elongation) +
            ", " + std::to_string(angle);
    }
};

// The largest errors of the field's description against star_at, in width
// (pixels), elongation and angle (degrees), over a 5 x 5 grid from the
// fraction `from` to the fraction `to` of the frame on each axis.
Error
worst_error(const Psf_field &field, double from, double to)
{
    Error e;
    for (int j = 0; j < 5; ++j) {
        for (int i = 0; i < 5; ++i) {
            const double x = (from + (to - from) * i / 4.0) * (k_width - 1.0);
            const double y =
                (from + (to - from) * j / 4.0) * (k_height - 1.0);
            const synth::Star truth = star_at(x, y, 1.0);
            const Shape_description d =
                describe_shape(field.family, field.shape_at(x, y));
            e.width = std::max(e.width, std::fabs(d.fwhm_major - truth.fwhm));
            e.elongation = std::max(e.elongation,
                std::fabs(d.elongation - truth.elongation));
            if (truth.elongation > 1.1) {
                double want = truth.angle_deg;
                while (want < 0.0) {
                    want += 180.0;
                }
                double off = std::fabs(d.angle_deg - want);
                off = std::min(off, 180.0 - off);
                e.angle = std::max(e.angle, off);
            }
        }
    }
    return e;
}

// On 300 stars whose shape varies across the frame, the description must
// use nearly all of them, find degree 2 and the exponent 3.5, and follow the
// true width and elongation within stated limits, more closely at degree 3.
// A poor first guess of the width must end at the same description, and a
// Gaussian must report a worse fit.
void
test_varying_shape()
{
    Scene s;
    build(s, 20, 15);
    const Frame_view view = make_frame_view(s.frame, &*s.layout, nullptr,
        65535.0f, s.detection, s.background, s.options.gain);
    const Psf_field field = measure_psf(view, s.found.sources, {});

    test::check(field.eligible >= 290, "varying shape: nearly all 300 "
        "stars are eligible, got " + std::to_string(field.eligible));
    test::check(field.used >= 0.9 * field.fitted, "varying shape: at least "
        "90% of the fitted stars are kept, " + std::to_string(field.used) +
        " of " + std::to_string(field.fitted));
    test::check_eq(field.order, 2, "varying shape: degree 2");
    test::check(std::fabs(field.beta - 3.5) < 0.1,
        "varying shape: exponent 3.5, got " + std::to_string(field.beta));
    test::check(field.median_reduced_chi2 > 0.9 &&
        field.median_reduced_chi2 < 1.1, "varying shape: chi2 near 1, got " +
        std::to_string(field.median_reduced_chi2));

    // The description against the truth. The synthetic shape is not a
    // polynomial of degree 2, so degree 2 follows it closely over most of
    // the field and less closely in the far corners; degree 3 follows it
    // there too.
    Psf_options cubic;
    cubic.order = 3;
    const Psf_field field3 = measure_psf(view, s.found.sources, cubic);
    const Error inner = worst_error(field, 0.15, 0.85);
    const Error whole = worst_error(field, 0.05, 0.95);
    const Error whole3 = worst_error(field3, 0.05, 0.95);
    test::check(inner.width < 0.05 && inner.elongation < 0.02 &&
        inner.angle < 4.0, "degree 2, inner field: width within 0.05 pixel, "
        "elongation within 0.02, orientation within 4 degrees; worst " +
        inner.text());
    test::check(whole.width < 0.12 && whole.elongation < 0.08,
        "degree 2, to the corners: width within 0.12 pixel and elongation "
        "within 0.08; worst " + whole.text());
    test::check(whole3.width < 0.06 && whole3.elongation < 0.04,
        "degree 3, to the corners: width within 0.06 pixel and elongation "
        "within 0.04; worst " + whole3.text());

    // A first guess twice too wide, or too narrow by half, ends at the
    // same description.
    for (double guess : {11.0, 2.7}) {
        Psf_options poor;
        poor.fwhm_guess = guess;
        const Psf_field again = measure_psf(view, s.found.sources, poor);
        test::check(std::fabs(again.fwhm_start - 5.3) < 0.6, "a guess of " +
            std::to_string(guess) + ": the fits restart near the true "
            "width, from " + std::to_string(again.fwhm_start));
        test::check(std::fabs(again.median_fwhm - field.median_fwhm) < 0.02
            && std::fabs(again.beta - field.beta) < 0.05, "a guess of " +
            std::to_string(guess) + ": same width and exponent, got " +
            std::to_string(again.median_fwhm) + " and " +
            std::to_string(again.beta));
    }

    // A Gaussian description of the same frame runs and says its model
    // fits worse.
    Psf_options gaussian;
    gaussian.family = Profile_family::Gaussian;
    const Psf_field g = measure_psf(view, s.found.sources, gaussian);
    test::check(g.median_reduced_chi2 > 1.5 * field.median_reduced_chi2,
        "a Gaussian fits these Moffat stars worse, chi2 " +
        std::to_string(g.median_reduced_chi2));
}

// 20 stars must lower the description to degree 1 and still give a width of
// about 5 at the center. No star bright enough and a degree above 3 are
// refused.
void
test_few_stars()
{
    // 20 stars support a plane (3 terms, 12 stars needed) but not degree 2
    // (6 terms, 24 needed).
    Scene s;
    build(s, 5, 4);
    const Frame_view view = make_frame_view(s.frame, &*s.layout, nullptr,
        65535.0f, s.detection, s.background, s.options.gain);
    const Psf_field field = measure_psf(view, s.found.sources, {});
    test::check_eq(field.order, 1, "20 stars: the degree drops to 1");
    test::check(field.unusable_share == 0.0 &&
        field.described_at(0.5 * k_width, 0.5 * k_height),
        "20 stars: the description gives a shape everywhere sampled");
    const Shape_description d = describe_shape(field.family,
        field.shape_at(0.5 * k_width, 0.5 * k_height));
    test::check(std::fabs(d.fwhm - 5.0) < 0.2, "20 stars: the width at the "
        "center is still about 5, got " + std::to_string(d.fwhm));

    // Asking for stars brighter than any there are.
    Psf_options strict;
    strict.min_snr = 1.0e6;
    bool threw = false;
    try {
        measure_psf(view, s.found.sources, strict);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "no star bright enough: refused with a count");

    threw = false;
    try {
        Psf_options wrong;
        wrong.order = 7;
        measure_psf(view, s.found.sources, wrong);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a degree above 3 is refused");
}

}  // namespace

// Runs the star shape tests, then checks that a description whose
// polynomials give no shape answers with a round star of the median width.
int
main()
{
    test_varying_shape();
    test_few_stars();
    // A description whose polynomials give no shape somewhere still
    // answers with a shape there: a round star of the frame's width. Here
    // a constant description with a negative entry gives none anywhere.
    {
        Psf_field broken;
        broken.family = Profile_family::Moffat;
        broken.beta = 3.0;
        broken.order = 0;
        broken.width = 1000;
        broken.height = 800;
        broken.wxx = {-1.0};
        broken.wxy = {0.0};
        broken.wyy = {2.0};
        broken.median_fwhm = 4.0;
        test::check(!broken.described_at(500.0, 400.0),
            "a negative entry describes no shape");
        const Shape stand_in = broken.shape_at(500.0, 400.0);
        const Shape_description d =
            describe_shape(broken.family, stand_in);
        test::check(stand_in.valid(broken.family) &&
            std::fabs(d.fwhm - 4.0) < 1e-9 &&
            std::fabs(d.elongation - 1.0) < 1e-9,
            "where there is no shape, a round star of the median width "
            "stands in");
        // With no median yet, the width the fits started from serves.
        broken.median_fwhm = 0.0;
        broken.fwhm_start = 2.5;
        test::check(std::fabs(describe_shape(broken.family,
            broken.shape_at(1.0, 1.0)).fwhm - 2.5) < 1e-9,
            "before a median exists, the starting width stands in");
        // A matrix that is not positive definite though both entries are.
        broken.wxx = {1.0};
        broken.wxy = {3.0};
        broken.wyy = {2.0};
        test::check(!broken.described_at(10.0, 10.0) &&
            broken.shape_at(10.0, 10.0).valid(broken.family),
            "a matrix that is not positive definite is no shape either");
        // A proper one is described, and is given back as it is.
        broken.wxy = {0.5};
        test::check(broken.described_at(10.0, 10.0),
            "a positive definite matrix describes a shape");
    }
    return test::test_result();
}
