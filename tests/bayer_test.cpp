// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/bayer_test.cpp
// Purpose:       Tests for the color filter layout (offsets, row order) and
//                for plane extraction on a mosaic whose pixel values encode
//                their own position.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <string>

#include "bayer.hpp"
#include "test_util.hpp"

namespace {

using objectica::Image;

// The text of the layout make_cfa_layout gives for those arguments, or "none"
// when it gives no layout.
std::string
layout(const std::string &pattern, int xoff, int yoff, bool bottom_up,
    long height)
{
    const auto l =
        objectica::make_cfa_layout(pattern, xoff, yoff, bottom_up, height);
    return l ? objectica::cfa_text(*l) : "none";
}

}  // namespace

// Holds make_cfa_layout to the effect of offsets and bottom-up row order on the
// pattern, green_positions to the 2 greens, and extract_plane to the 4 planes
// of a 6 x 5 mosaic with the odd last row dropped. Takes no arguments.
int
main()
{
    test::check_eq(layout("RGGB", 0, 0, false, 100), std::string("RGGB"),
        "plain pattern");
    test::check_eq(layout("rggb", 0, 0, false, 100), std::string("RGGB"),
        "lower case accepted");
    test::check_eq(layout("RGGB", 1, 0, false, 100), std::string("GRBG"),
        "odd column offset exchanges columns");
    test::check_eq(layout("RGGB", 0, 1, false, 100), std::string("GBRG"),
        "odd row offset exchanges rows");
    test::check_eq(layout("RGGB", 1, 1, false, 100), std::string("BGGR"),
        "both offsets");
    test::check_eq(layout("RGGB", 2, 2, false, 100), std::string("RGGB"),
        "even offsets change nothing");
    test::check_eq(layout("RGGB", 0, 0, true, 100), std::string("GBRG"),
        "bottom-up with even height exchanges rows");
    test::check_eq(layout("RGGB", 0, 0, true, 101), std::string("RGGB"),
        "bottom-up with odd height does not");
    test::check_eq(layout("RGB", 0, 0, false, 100), std::string("none"),
        "3 letters rejected");
    test::check_eq(layout("RGGX", 0, 0, false, 100), std::string("none"),
        "unknown letter rejected");

    const auto rggb = objectica::make_cfa_layout("RGGB", 0, 0, false, 4);
    const auto greens = objectica::green_positions(*rggb);
    test::check(greens && greens->first == 1 && greens->second == 2,
        "RGGB has green at positions 1 and 2");
    const auto odd = objectica::make_cfa_layout("RRGB", 0, 0, false, 4);
    test::check(!objectica::green_positions(*odd).has_value(),
        "a layout without 2 greens has no green pair");

    // A 6 x 5 mosaic where pixel (x, y) holds 10 * y + x. The odd final row
    // must be dropped, leaving 3 x 2 planes.
    Image mosaic;
    mosaic.width = 6;
    mosaic.height = 5;
    for (long y = 0; y < 5; ++y) {
        for (long x = 0; x < 6; ++x) {
            mosaic.pixels.push_back(static_cast<float>(10 * y + x));
        }
    }
    for (int index = 0; index < 4; ++index) {
        const Image plane = objectica::extract_plane(mosaic, index);
        const std::string tag = "plane " + std::to_string(index);
        test::check_eq(plane.width, 3L, tag + " width");
        test::check_eq(plane.height, 2L, tag + " height");
        test::check_eq(plane.pixels.size(), std::size_t(6), tag + " count");
        const long dx = index % 2;
        const long dy = index / 2;
        for (long y = 0; y < plane.height; ++y) {
            for (long x = 0; x < plane.width; ++x) {
                const float want =
                    static_cast<float>(10 * (2 * y + dy) + 2 * x + dx);
                test::check_eq(plane.at(x, y), want,
                    tag + " pixel " + std::to_string(x) + "," +
                    std::to_string(y));
            }
        }
    }
    return test::test_result();
}
