// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/calibrate_test.cpp
// Purpose:       Tests for calibrate(): dark and bias subtraction with unit
//                scaling, flat division per mosaic position and as a whole,
//                the flat floor, negative values, and size mismatches.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

#include "calibrate.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// An image of width x height pixels, all of that value.
Image
filled(long width, long height, float value)
{
    Image im;
    im.width = width;
    im.height = height;
    im.pixels.assign(static_cast<std::size_t>(width * height), value);
    return im;
}

// True when a and b differ by no more than tol.
bool
near(double a, double b, double tol)
{
    return std::fabs(a - b) <= tol;
}

// True when every pixel of the image is within tol of want.
bool
all_near(const Image &im, double want, double tol)
{
    for (float v : im.pixels) {
        if (!near(v, want, tol)) {
            return false;
        }
    }
    return true;
}

}  // namespace

// Holds calibrate to its arithmetic on 6 x 4 images: a dark scaled to camera
// units, a bias not subtracted twice, a flat normalized per color group, a dead
// flat pixel counted and not divided by, negatives kept and counted, the same
// pixels from 1 thread and 7, and refusal of masters of the wrong size, without
// pixels, or all zero. Takes no arguments.
int
main()
{
    const Master none;
    Calibration_options opts;

    // No masters: the light comes back unchanged.
    {
        const Image light = filled(6, 4, 1234.0f);
        const Calibration_result r = calibrate(light, none, none, none, opts);
        test::check(all_near(r.image, 1234.0, 0), "no masters: unchanged");
        test::check_eq(r.negative_pixels, 0L, "no negatives");
    }

    // Dark in PixInsight's 0 to 1 units: 0.0076 x 65535 = 498.066 ADU.
    const Image light = filled(6, 4, 4000.0f);
    const Image dark01 = filled(6, 4, 0.0076f);
    Master dark;
    dark.image = &dark01;
    dark.adu_scale = 65535.0;
    {
        const Calibration_result r = calibrate(light, none, dark, none, opts);
        test::check(all_near(r.image, 4000.0 - 0.0076 * 65535.0, 0.01),
            "dark is scaled to camera units before subtraction");
    }

    // Bias alone is subtracted; with a dark present it is not subtracted
    // again, because the dark already contains it.
    const Image bias_adu = filled(6, 4, 500.0f);
    Master bias;
    bias.image = &bias_adu;
    {
        Calibration_result r = calibrate(light, bias, none, none, opts);
        test::check(all_near(r.image, 3500.0, 0.001), "bias alone");
        r = calibrate(light, bias, dark, none, opts);
        test::check(all_near(r.image, 4000.0 - 0.0076 * 65535.0, 0.01),
            "bias is not subtracted twice when a dark is given");
    }

    // A flat with a different level at each mosaic position, as a color
    // sensor under white light gives: 0.4, 0.6 / 0.6, 0.3.
    Image flat = filled(6, 4, 0.0f);
    const float levels[4] = {0.4f, 0.6f, 0.6f, 0.3f};
    for (long y = 0; y < 4; ++y) {
        for (long x = 0; x < 6; ++x) {
            flat.pixels[static_cast<std::size_t>(y * 6 + x)] =
                levels[(y % 2) * 2 + (x % 2)];
        }
    }
    Master flat_master;
    flat_master.image = &flat;
    {
        opts.flat_group = cfa_groups("RGGB");
        test::check(opts.flat_group == std::array<int, 4>{0, 1, 1, 2},
            "RGGB groups its 2 greens together");
        test::check(cfa_groups("GRBG") == std::array<int, 4>{0, 1, 2, 0},
            "GRBG groups positions 0 and 3");
        const Calibration_result r =
            calibrate(light, none, none, flat_master, opts);
        test::check(near(r.flat_means[0], 0.4, 1e-6) &&
            near(r.flat_means[1], 0.6, 1e-6) &&
            near(r.flat_means[2], 0.6, 1e-6) &&
            near(r.flat_means[3], 0.3, 1e-6), "mean per color");
        test::check(all_near(r.image, 4000.0, 0.01),
            "per-color normalization leaves a flat field's level alone");

        // The 2 green positions rarely respond identically. Normalizing
        // them by one mean brings both to a common response.
        Image uneven = flat;
        for (long y = 0; y < 4; ++y) {
            for (long x = 0; x < 6; ++x) {
                if (y % 2 == 0 && x % 2 == 1) {
                    uneven.pixels[static_cast<std::size_t>(y * 6 + x)] =
                        0.58f;
                }
            }
        }
        Master um;
        um.image = &uneven;
        const Calibration_result g = calibrate(light, none, none, um, opts);
        test::check(near(g.flat_means[1], 0.59, 1e-6) &&
            near(g.flat_means[2], 0.59, 1e-6),
            "both greens are normalized by their common mean");
        test::check(near(g.image.at(1, 0), 4000.0 * 0.59 / 0.58, 0.01) &&
            near(g.image.at(0, 1), 4000.0 * 0.59 / 0.60, 0.01),
            "so the weaker green is raised and the stronger lowered");

        opts.flat_group = {0, 0, 0, 0};
        const Calibration_result whole =
            calibrate(light, none, none, flat_master, opts);
        const double mean = (0.4 + 0.6 + 0.6 + 0.3) / 4.0;
        test::check(near(whole.flat_means[0], mean, 1e-6),
            "whole-frame mean");
        test::check(near(whole.image.at(0, 0), 4000.0 * mean / 0.4, 0.01) &&
            near(whole.image.at(1, 1), 4000.0 * mean / 0.3, 0.01),
            "whole-frame normalization rescales each position");
        opts.flat_group = cfa_groups("RGGB");
    }

    // Vignetting within one position is divided out: a corner pixel at 80%
    // of its position's level is raised by 1 / 0.8.
    {
        Image vignetted = flat;
        vignetted.pixels[0] = 0.4f * 0.8f;
        Master vm;
        vm.image = &vignetted;
        const Calibration_result r = calibrate(light, none, none, vm, opts);
        const double mean = (0.4 * 5 + 0.32) / 6.0;    // 6 pixels at pos 0
        test::check(near(r.flat_means[0], mean, 1e-6), "mean with a dim "
            "pixel");
        test::check(near(r.image.at(0, 0), 4000.0 * mean / 0.32, 0.01),
            "a dim flat pixel raises the light pixel");
    }

    // A dead flat pixel is not divided by; it is counted.
    {
        Image dead = flat;
        dead.pixels[7] = 0.0f;
        Master dm;
        dm.image = &dead;
        const Calibration_result r = calibrate(light, none, none, dm, opts);
        test::check_eq(r.flat_floor_pixels, 1L, "one pixel under the floor");
        test::check(near(r.image.pixels[7], 4000.0, 0.001),
            "that pixel is left undivided, not made infinite");
    }

    // Negative results are kept and counted, not clipped.
    {
        const Image faint = filled(6, 4, 400.0f);
        const Calibration_result r = calibrate(faint, none, dark, none, opts);
        test::check_eq(r.negative_pixels, 24L, "all 24 pixels negative");
        test::check(r.image.at(0, 0) < 0.0f, "negative value kept");
    }

    // The thread count must not change the answer.
    {
        opts.threads = 1;
        const Calibration_result one =
            calibrate(light, none, dark, flat_master, opts);
        opts.threads = 7;
        const Calibration_result many =
            calibrate(light, none, dark, flat_master, opts);
        test::check(one.image.pixels == many.image.pixels,
            "1 thread and 7 threads give identical pixels");
        opts.threads = 0;
    }

    // Size mismatches and empty masters stop with a message.
    for (int which = 0; which < 3; ++which) {
        const Image wrong = filled(5, 4, 1.0f);
        Master m;
        m.image = &wrong;
        bool threw = false;
        try {
            calibrate(light, which == 0 ? m : none, which == 1 ? m : none,
                which == 2 ? m : none, opts);
        } catch (const std::runtime_error &e) {
            threw = std::string(e.what()).find("5 x 4") != std::string::npos;
        }
        test::check(threw, "wrong-size master " + std::to_string(which) +
            " is refused, naming its size");
    }
    {
        Image header_only;
        header_only.width = 6;
        header_only.height = 4;
        Master m;
        m.image = &header_only;
        bool threw = false;
        try {
            calibrate(light, none, m, none, opts);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a master read without pixels is refused");
    }
    {
        const Image zero = filled(6, 4, 0.0f);
        Master m;
        m.image = &zero;
        bool threw = false;
        try {
            calibrate(light, none, none, m, opts);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "an all-zero flat is refused");
    }
    return test::test_result();
}
