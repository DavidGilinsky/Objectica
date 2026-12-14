// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/detection_test.cpp
// Purpose:       Tests the detection image: which pixels feed it on a mosaic
//                and on a monochrome frame, the flags, and where its pixels
//                lie on the frame.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <stdexcept>
#include <vector>

#include "detection.hpp"
#include "synth_frame.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// An image of w x h in which pixel (x, y) holds 1000 * y + x.
Image
ramp(long w, long h)
{
    Image im;
    im.width = w;
    im.height = h;
    im.pixels.resize(static_cast<std::size_t>(w * h));
    for (long y = 0; y < h; ++y) {
        for (long x = 0; x < w; ++x) {
            im.pixels[static_cast<std::size_t>(y * w + x)] =
                static_cast<float>(1000 * y + x);
        }
    }
    return im;
}

// For an RGGB and a GRBG mosaic the detection image is half the size, each of
// its pixels the mean of the cell's 2 greens, and frame_x and frame_y give the
// cell's center in frame pixels.
void
test_mosaic()
{
    // RGGB: green at (1, 0) and (0, 1) of each cell.
    const Image frame = ramp(8, 6);
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, 6);
    test::check(layout.has_value(), "RGGB layout");
    const Detection_image det =
        make_detection_image(frame, &*layout, nullptr, 60000.0f, 1);
    test::check_eq(det.image.width, 4L, "mosaic: half width");
    test::check_eq(det.image.height, 3L, "mosaic: half height");
    test::check_eq(det.step, 2, "mosaic: step");
    test::check_eq(det.averaged, 2, "mosaic: 2 pixels averaged");
    // Cell (1, 2) covers frame pixels x 2..3, y 4..5. Greens: (3, 4) and
    // (2, 5), values 4003 and 5002.
    test::check_eq(det.image.at(1, 2), 4502.5f, "mosaic: mean of the greens");
    test::check_eq(det.frame_x(1.0), 2.5, "mosaic: cell center x");
    test::check_eq(det.frame_y(2.0), 4.5, "mosaic: cell center y");

    // GRBG: green at (0, 0) and (1, 1).
    const auto grbg = make_cfa_layout("GRBG", 0, 0, false, 6);
    const Detection_image det2 =
        make_detection_image(frame, &*grbg, nullptr, 60000.0f, 1);
    // Cell (1, 2): (2, 4) and (3, 5), values 4002 and 5003.
    test::check_eq(det2.image.at(1, 2), 4502.5f, "GRBG: mean of the greens");
    test::check_eq(det2.image.at(0, 0), 500.5f, "GRBG: first cell");
}

// In a noiseless synthetic frame whose red and blue pixels differ from the
// green sky of 1000, every detection pixel is 1000.
void
test_red_and_blue_are_ignored()
{
    synth::Options o;
    o.width = 64;
    o.height = 64;
    o.noise = false;
    o.sky = 1000.0;
    const Image frame = synth::make_frame(o, {});
    test::check_eq(frame.at(0, 0), 550.0f, "synthetic red pixel");
    test::check_eq(frame.at(1, 1), 750.0f, "synthetic blue pixel");
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, o.height);
    const Detection_image det =
        make_detection_image(frame, &*layout, nullptr, 60000.0f, 1);
    bool all = true;
    for (float v : det.image.pixels) {
        all = all && v == 1000.0f;
    }
    test::check(all, "detection image holds only green light");
}

// A bad or saturated green pixel flags its cell, and a bad red or saturated
// blue pixel flags nothing.
void
test_flags()
{
    Image frame = ramp(8, 6);
    std::vector<std::uint8_t> bad(frame.pixels.size(), 0);
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, 6);
    // A bad green pixel at (3, 4) flags cell (1, 2); a bad red pixel at
    // (0, 0) flags nothing.
    bad[static_cast<std::size_t>(4 * 8 + 3)] = 1;
    bad[0] = 1;
    // A saturated green at (1, 0) flags cell (0, 0); a saturated blue at
    // (5, 1) flags nothing.
    frame.pixels[1] = 65535.0f;
    frame.pixels[static_cast<std::size_t>(1 * 8 + 5)] = 65535.0f;
    const Detection_image det =
        make_detection_image(frame, &*layout, &bad, 60000.0f, 1);
    test::check_eq(static_cast<int>(det.flags[2 * 4 + 1]),
        static_cast<int>(k_det_bad), "bad green flags its cell");
    test::check_eq(static_cast<int>(det.flags[0]),
        static_cast<int>(k_det_saturated), "saturated green flags its cell");
    test::check_eq(det.bad, 1L, "one bad cell");
    test::check_eq(det.saturated, 1L, "one saturated cell");
}

// With no mosaic the detection image is the frame, pixel for pixel, with bad
// and saturated pixels flagged.
void
test_monochrome()
{
    Image frame = ramp(5, 3);
    frame.pixels[7] = 65000.0f;
    std::vector<std::uint8_t> bad(frame.pixels.size(), 0);
    bad[2] = 4;
    const Detection_image det =
        make_detection_image(frame, nullptr, &bad, 60000.0f, 1);
    test::check_eq(det.image.width, 5L, "mono: same width");
    test::check_eq(det.step, 1, "mono: step");
    test::check_eq(det.averaged, 1, "mono: 1 pixel averaged");
    test::check_eq(det.image.at(3, 2), 2003.0f, "mono: same values");
    test::check_eq(det.frame_x(3.0), 3.0, "mono: same position");
    test::check_eq(static_cast<int>(det.flags[2]),
        static_cast<int>(k_det_bad), "mono: bad flag");
    test::check_eq(static_cast<int>(det.flags[7]),
        static_cast<int>(k_det_saturated), "mono: saturated flag");
}

// A bad pixel map of the wrong size, and a mosaic with 1 green position, are
// refused.
void
test_refusals()
{
    const Image frame = ramp(8, 6);
    bool threw = false;
    try {
        std::vector<std::uint8_t> wrong(5, 0);
        make_detection_image(frame, nullptr, &wrong, 60000.0f, 1);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a bad pixel map of the wrong size is refused");

    threw = false;
    try {
        Cfa_layout odd;
        odd.cell[0] = 'R';
        odd.cell[1] = 'G';
        odd.cell[2] = 'B';
        odd.cell[3] = 'B';
        make_detection_image(frame, &odd, nullptr, 60000.0f, 1);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a mosaic with 1 green position is refused");
}

}  // namespace

// Runs the detection image tests. Takes no arguments.
int
main()
{
    test_mosaic();
    test_red_and_blue_are_ignored();
    test_flags();
    test_monochrome();
    test_refusals();
    return test::test_result();
}
