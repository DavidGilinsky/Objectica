// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/background_test.cpp
// Purpose:       Tests the sky and noise estimate on synthetic frames whose
//                sky, slope and noise are known: flat and sloped skies,
//                stars, an object covering a whole cell, and flagged
//                pixels.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <random>
#include <stdexcept>
#include <vector>

#include "background.hpp"
#include "detection.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// The detection image of a synthetic frame, with an RGGB layout when the
// options ask for a mosaic and a saturation level of 60000.
Detection_image
detect(const Image &frame, const synth::Options &o)
{
    if (!o.mosaic) {
        return make_detection_image(frame, nullptr, nullptr, 60000.0f);
    }
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, o.height);
    return make_detection_image(frame, &*layout, nullptr, 60000.0f);
}

// True when got is within tolerance of want.
bool
near(double got, double want, double tolerance)
{
    return std::fabs(got - want) <= tolerance;
}

// count stars at uniformly random places in the frame, with fluxes from 3000 to
// 300000 spread evenly in magnitude. The seed is fixed, so every run draws the
// same stars.
std::vector<synth::Star>
scattered_stars(const synth::Options &o, int count)
{
    std::mt19937_64 rng(7);
    std::uniform_real_distribution<double> ux(0.0, o.width - 1.0);
    std::uniform_real_distribution<double> uy(0.0, o.height - 1.0);
    std::uniform_real_distribution<double> mag(0.0, 2.0);
    std::vector<synth::Star> stars;
    for (int i = 0; i < count; ++i) {
        synth::Star s;
        s.x = ux(rng);
        s.y = uy(rng);
        s.flux = 3.0e3 * std::pow(10.0, mag(rng));
        stars.push_back(s);
    }
    return stars;
}

// A flat sky: the level and the noise come back, in every cell.
void
test_flat_sky()
{
    synth::Options o;
    o.width = 1024;
    o.height = 768;
    const Image frame = synth::make_frame(o, {});
    const Detection_image det = detect(frame, o);
    const Background bg = estimate_background(det.image, &det.flags, {});
    test::check_eq(bg.nx, 8L, "512 / 64 cells across");
    test::check_eq(bg.ny, 6L, "384 / 64 cells down");
    test::check_eq(bg.cells_filled, 0L, "every cell has its own estimate");

    // The detection image averages 2 pixels, so its noise is the single
    // pixel's divided by the square root of 2.
    const double want_noise = synth::pixel_noise(o, o.sky) / std::sqrt(2.0);
    test::check(near(bg.median_sky, o.sky, 1.0), "flat: median sky within "
        "1 unit of 1000, got " + std::to_string(bg.median_sky));
    test::check(near(bg.median_noise, want_noise, 0.02 * want_noise),
        "flat: noise within 2% of " + std::to_string(want_noise) + ", got " +
        std::to_string(bg.median_noise));
    bool cells_ok = true;
    for (std::size_t i = 0; i < bg.sky.size(); ++i) {
        cells_ok = cells_ok && near(bg.sky[i], o.sky, 4.0) &&
            near(bg.noise[i], want_noise, 0.05 * want_noise);
    }
    test::check(cells_ok, "flat: every cell within 4 units and 5% in noise");
}

// A sloped sky is followed, including in the half cell at each edge.
void
test_sloped_sky()
{
    synth::Options o;
    o.width = 1024;
    o.height = 768;
    o.sky_slope_x = 0.4;
    o.sky_slope_y = -0.25;
    const Image frame = synth::make_frame(o, {});
    const Detection_image det = detect(frame, o);
    const Background bg = estimate_background(det.image, &det.flags, {});
    double worst = 0.0;
    for (long y = 0; y < det.image.height; y += 7) {
        for (long x = 0; x < det.image.width; x += 7) {
            const double truth = o.sky + o.sky_slope_x * det.frame_x(x) +
                o.sky_slope_y * det.frame_y(y);
            worst = std::max(worst, std::fabs(bg.sky_at(x, y) - truth));
        }
    }
    // The noise of the detection image is about 45 units here; the sky
    // must be known far better than that.
    test::check(worst < 6.0, "slope: sky within 6 units everywhere, worst " +
        std::to_string(worst));
    const double corner_truth = o.sky;
    test::check(near(bg.sky_at(0, 0), corner_truth, 6.0),
        "slope: followed into the corner");
}

// Stars do not raise the sky or the noise. The field is about as crowded
// as the real frame the design was measured on (1 star per 7900 pixels),
// with fluxes from below the detection limit to 100 times above it.
void
test_stars_are_set_aside()
{
    synth::Options o;
    o.width = 1024;
    o.height = 768;
    const Image frame = synth::make_frame(o, scattered_stars(o, 100));
    const Detection_image det = detect(frame, o);
    const Background bg = estimate_background(det.image, &det.flags, {});
    const double want_noise = synth::pixel_noise(o, o.sky) / std::sqrt(2.0);
    test::check(near(bg.median_sky, o.sky, 2.0), "stars: median sky within "
        "2 units of 1000, got " + std::to_string(bg.median_sky));
    test::check(near(bg.median_noise, want_noise, 0.03 * want_noise),
        "stars: noise within 3%, got " + std::to_string(bg.median_noise));
}

// An object covering a whole cell (a galaxy, a very bright star) does not
// lift the sky under it.
void
test_large_object()
{
    synth::Options o;
    o.width = 1024;
    o.height = 768;
    Image frame = synth::make_frame(o, {});
    for (long y = 250; y < 400; ++y) {
        for (long x = 500; x < 650; ++x) {
            frame.pixels[static_cast<std::size_t>(y * o.width + x)] +=
                5000.0f;
        }
    }
    const Detection_image det = detect(frame, o);
    const Background bg = estimate_background(det.image, &det.flags, {});
    // Frame (575, 325) is detection (287, 162), in the middle of the block.
    test::check(near(bg.sky_at(287, 162), o.sky, 5.0),
        "large object: sky under it within 5 units, got " +
        std::to_string(bg.sky_at(287, 162)));
}

// Flagged pixels are left out, and a cell with nothing usable takes its
// neighbors' values.
void
test_flagged_pixels()
{
    synth::Options o;
    o.width = 1024;
    o.height = 768;
    Image frame = synth::make_frame(o, {});
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, o.height);
    std::vector<std::uint8_t> bad(frame.pixels.size(), 0);
    // Frame x 128..255, y 128..255 is detection cell (1, 1) exactly.
    for (long y = 128; y < 256; ++y) {
        for (long x = 128; x < 256; ++x) {
            const std::size_t at = static_cast<std::size_t>(y * o.width + x);
            frame.pixels[at] = 30000.0f;
            bad[at] = 1;
        }
    }
    const Detection_image det =
        make_detection_image(frame, &*layout, &bad, 60000.0f);
    const Background bg = estimate_background(det.image, &det.flags, {});
    test::check_eq(bg.cells_filled, 1L, "flags: 1 cell without an estimate");
    test::check(near(bg.sky_at(96, 96), o.sky, 4.0),
        "flags: the flagged cell takes the sky around it, got " +
        std::to_string(bg.sky_at(96, 96)));
}

// A monochrome frame of 300 x 200, which cells of 64 do not divide: 4 cells
// across with the last taking the remainder, the sky and a single pixel's noise
// recovered, the far corner within 12 units, and render_sky giving an image of
// the same size that equals sky_at.
void
test_monochrome_and_ragged_edges()
{
    synth::Options o;
    o.mosaic = false;
    o.width = 300;    // 4 cells of 64 and 44 left over
    o.height = 200;
    const Image frame = synth::make_frame(o, {});
    const Detection_image det = detect(frame, o);
    const Background bg = estimate_background(det.image, &det.flags, {});
    test::check_eq(bg.nx, 4L, "ragged: the last cell takes the remainder");
    test::check_eq(bg.ny, 3L, "ragged: 3 cells down");
    const double want_noise = synth::pixel_noise(o, o.sky);
    test::check(near(bg.median_sky, o.sky, 3.0), "mono: sky");
    test::check(near(bg.median_noise, want_noise, 0.04 * want_noise),
        "mono: a single pixel's noise, got " +
        std::to_string(bg.median_noise));
    test::check(near(bg.sky_at(299, 199), o.sky, 12.0),
        "ragged: the far corner");

    const Image sky = render_sky(bg);
    test::check_eq(sky.width, 300L, "rendered sky has the image's size");
    test::check_eq(sky.at(150, 100), bg.sky_at(150, 100),
        "rendered sky equals sky_at");
}

// An image smaller than a cell, and one with every pixel flagged, are refused.
void
test_refusals()
{
    Image small;
    small.width = 32;
    small.height = 32;
    small.pixels.assign(32 * 32, 1.0f);
    bool threw = false;
    try {
        estimate_background(small, nullptr, {});
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "an image smaller than a cell is refused");

    Image im;
    im.width = 128;
    im.height = 128;
    im.pixels.assign(128 * 128, 1.0f);
    std::vector<std::uint8_t> all(im.pixels.size(), 1);
    threw = false;
    try {
        estimate_background(im, &all, {});
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "an image with no usable pixel is refused");
}

}  // namespace

// Runs the background tests on synthetic frames. Takes no arguments.
int
main()
{
    test_flat_sky();
    test_sloped_sky();
    test_stars_are_set_aside();
    test_large_object();
    test_flagged_pixels();
    test_monochrome_and_ragged_edges();
    test_refusals();
    return test::test_result();
}
