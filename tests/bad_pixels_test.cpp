// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/bad_pixels_test.cpp
// Purpose:       Tests for bad pixel detection from a master dark and a
//                master flat, and for repair from good neighbors of the same
//                mosaic position, including clusters and image edges.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "bad_pixels.hpp"
#include "fits_fixture.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

// An image of w x h pixels, all of value v.
Image
filled(long w, long h, float v)
{
    Image im;
    im.width = w;
    im.height = h;
    im.pixels.assign(static_cast<std::size_t>(w * h), v);
    return im;
}

// The pixel at (x, y), to read or set.
float &
px(Image &im, long x, long y)
{
    return im.pixels[static_cast<std::size_t>(y * im.width + x)];
}

// The map's flags at (x, y).
std::uint8_t
flag(const Bad_pixel_map &m, long x, long y)
{
    return m.flags[static_cast<std::size_t>(y * m.width + x)];
}

// A dark with a little structure, so the robust spread is not zero.
Image
quiet_dark(long w, long h)
{
    Image d = filled(w, h, 500.0f);
    for (long i = 0; i < w * h; ++i) {
        d.pixels[static_cast<std::size_t>(i)] +=
            static_cast<float>((i * 7919 % 5) - 2) * 0.5f;    // -1 to +1
    }
    return d;
}

}  // namespace

// Holds find_bad_pixels to hot pixels in a dark (a limit in camera units, a
// sigma rule in a noisy dark) and to abnormal response in a flat judged per
// color, and repair_bad_pixels to the median of good neighbors of the same
// mosaic position, with a block too large left alone and flagged. Also: 1
// thread and 7 agree, mismatched inputs are refused, and a map written as 8-bit
// FITS reads back. Takes no arguments.
int
main()
{
    Bad_pixel_options opts;

    // ---- hot pixels from the dark ----
    {
        Image dark = quiet_dark(200, 150);
        px(dark, 10, 10) = 700.0f;     // 200 over: hot
        px(dark, 100, 70) = 599.0f;    // 99 over: under the 100 limit
        px(dark, 101, 70) = 602.0f;    // 102 over: hot
        px(dark, 199, 149) = 5000.0f;  // the last pixel, in a partial tile
        px(dark, 50, 50) = 400.0f;     // well below: not hot
        const Bad_pixel_map map = find_bad_pixels(&dark, 1.0, nullptr, opts);
        test::check_eq(map.hot, 3L, "3 hot pixels found");
        test::check(flag(map, 10, 10) == k_bad_hot &&
            flag(map, 101, 70) == k_bad_hot &&
            flag(map, 199, 149) == k_bad_hot, "at the right places");
        test::check(flag(map, 100, 70) == 0, "99 units over is not hot");
        test::check(flag(map, 50, 50) == 0, "a low dark pixel is not hot");
        test::check_eq(map.total(), 3L, "nothing else is marked");

        // A lower limit finds the 99-unit pixel too.
        Bad_pixel_options low = opts;
        low.hot_adu = 50.0;
        test::check_eq(find_bad_pixels(&dark, 1.0, nullptr, low).hot, 4L,
            "a 50 unit limit finds 4");

        // The same dark in PixInsight's 0 to 1 units gives the same map.
        Image scaled = dark;
        for (float &v : scaled.pixels) {
            v /= 65535.0f;
        }
        const Bad_pixel_map scaled_map =
            find_bad_pixels(&scaled, 65535.0, nullptr, opts);
        test::check(scaled_map.flags == map.flags,
            "the limit is in camera units whatever units the dark is in");
    }

    // A noisy dark: the sigma rule keeps ordinary pixels from being marked.
    {
        Image noisy = filled(128, 128, 500.0f);
        for (long i = 0; i < 128 * 128; ++i) {
            noisy.pixels[static_cast<std::size_t>(i)] +=
                static_cast<float>((i * 7919 % 81) - 40);    // -40 to +40
        }
        px(noisy, 5, 5) = 500.0f + 150.0f;    // 150 over, but under 10 sigma
        test::check_eq(find_bad_pixels(&noisy, 1.0, nullptr, opts).hot, 0L,
            "in a noisy dark, 150 units is within 10 sigma and not hot");
        px(noisy, 5, 5) = 500.0f + 2000.0f;
        test::check_eq(find_bad_pixels(&noisy, 1.0, nullptr, opts).hot, 1L,
            "2000 units is hot even there");
    }

    // ---- response from the flat, judged within each color ----
    {
        // RGGB flat: red 0.44, greens 0.58, blue 0.32. Blue is below 0.7 of
        // the frame's median, but normal for blue.
        Image flat = filled(128, 128, 0.0f);
        const float levels[4] = {0.44f, 0.58f, 0.58f, 0.32f};
        for (long y = 0; y < 128; ++y) {
            for (long x = 0; x < 128; ++x) {
                px(flat, x, y) = levels[(y % 2) * 2 + (x % 2)];
            }
        }
        test::check_eq(find_bad_pixels(nullptr, 1.0, &flat, opts).total(),
            0L, "a clean color flat marks nothing: each color is judged "
            "against itself");
        px(flat, 20, 20) = 0.44f * 0.5f;    // red, half response
        px(flat, 21, 21) = 0.32f * 1.5f;    // blue, 1.5 times
        px(flat, 31, 30) = 0.58f * 0.8f;    // green at 0.8: within limits
        const Bad_pixel_map map = find_bad_pixels(nullptr, 1.0, &flat, opts);
        test::check(map.low_response == 1 && map.high_response == 1 &&
            flag(map, 20, 20) == k_bad_low_response &&
            flag(map, 21, 21) == k_bad_high_response &&
            flag(map, 31, 30) == 0, "a dim and a bright pixel are found; "
            "one at 0.8 is not");

        // Treated as monochrome, the same clean flat looks full of faults.
        Bad_pixel_options mono = opts;
        mono.cfa = false;
        Image clean = flat;
        px(clean, 20, 20) = 0.44f;
        px(clean, 21, 21) = 0.32f;
        px(clean, 31, 30) = 0.58f;
        test::check(find_bad_pixels(nullptr, 1.0, &clean, mono).total() > 0,
            "which is why the mosaic must be known");

        // Dark and flat together: flags combine.
        Image dark = quiet_dark(128, 128);
        px(dark, 20, 20) = 900.0f;
        const Bad_pixel_map both = find_bad_pixels(&dark, 1.0, &flat, opts);
        test::check(flag(both, 20, 20) == (k_bad_hot | k_bad_low_response),
            "a pixel bad on both counts carries both flags");
    }

    // ---- repair ----
    {
        // Each mosaic position has its own level; a repair must draw on its
        // own position only.
        Image im = filled(40, 40, 0.0f);
        const float levels[4] = {1000.0f, 2000.0f, 2100.0f, 3000.0f};
        for (long y = 0; y < 40; ++y) {
            for (long x = 0; x < 40; ++x) {
                px(im, x, y) = levels[(y % 2) * 2 + (x % 2)];
            }
        }
        const Image original = im;
        Bad_pixel_map map;
        map.width = 40;
        map.height = 40;
        map.flags.assign(1600, 0);
        auto mark = [&](long x, long y) {
            map.flags[static_cast<std::size_t>(y * 40 + x)] = k_bad_hot;
            px(im, x, y) = 60000.0f;
        };
        mark(10, 10);    // red, isolated
        mark(21, 21);    // blue, isolated
        mark(0, 0);      // red, in the corner: 3 neighbors in the image
        mark(39, 20);    // green, on the right edge
        // A 3 x 3 block of one color (9 red pixels 2 apart): the center has
        // no good neighbor in the first ring.
        for (long j = -1; j <= 1; ++j) {
            for (long i = -1; i <= 1; ++i) {
                mark(30 + 2 * i, 30 + 2 * j);
            }
        }
        const Repair_result r = repair_bad_pixels(im, map, opts);
        test::check_eq(r.repaired, 13L, "all 13 marked pixels repaired");
        test::check_eq(r.unrepaired, 0L, "none left");
        test::check(px(im, 10, 10) == 1000.0f && px(im, 21, 21) == 3000.0f,
            "each takes the level of its own mosaic position");
        test::check(px(im, 0, 0) == 1000.0f && px(im, 39, 20) == 2000.0f,
            "corner and edge pixels are repaired from what neighbors exist");
        test::check(px(im, 30, 30) == 1000.0f,
            "the center of a block reaches to the second ring");
        bool untouched = true;
        for (long i = 0; i < 1600; ++i) {
            if (map.flags[static_cast<std::size_t>(i)] == 0 &&
                im.pixels[static_cast<std::size_t>(i)] !=
                original.pixels[static_cast<std::size_t>(i)]) {
                untouched = false;
            }
        }
        test::check(untouched, "no good pixel was changed");

        // The median, not the mean: one bright star pixel among the
        // neighbors does not leak into the repair.
        Image star = original;
        Bad_pixel_map one;
        one.width = 40;
        one.height = 40;
        one.flags.assign(1600, 0);
        one.flags[static_cast<std::size_t>(10 * 40 + 10)] = k_bad_hot;
        px(star, 10, 10) = 60000.0f;
        px(star, 12, 10) = 50000.0f;    // a neighbor of the same position
        repair_bad_pixels(star, one, opts);
        test::check(px(star, 10, 10) == 1000.0f,
            "a single bright neighbor does not raise the repaired value");
    }

    // A block too large to repair is left alone and marked.
    {
        Image im = filled(20, 20, 100.0f);
        Bad_pixel_map map;
        map.width = 20;
        map.height = 20;
        map.flags.assign(400, k_bad_hot);    // everything bad
        map.flags[0] = 0;
        const Image before = im;
        Bad_pixel_options mono = opts;
        mono.cfa = false;
        const Repair_result r = repair_bad_pixels(im, map, mono);
        test::check(r.repaired == 0 && r.unrepaired == 399,
            "with 1 good pixel in the frame, nothing can be repaired");
        test::check(im.pixels == before.pixels, "and nothing is changed");
        test::check((flag(map, 5, 5) & k_bad_unrepaired) != 0 &&
            (flag(map, 5, 5) & k_bad_hot) != 0,
            "unrepaired pixels keep their reason and gain the flag");
    }

    // The thread count must not change the result.
    {
        Image dark = quiet_dark(300, 200);
        for (long i = 0; i < 300 * 200; i += 97) {
            dark.pixels[static_cast<std::size_t>(i)] = 4000.0f;
        }
        Bad_pixel_options one = opts;
        one.threads = 1;
        Bad_pixel_options many = opts;
        many.threads = 7;
        Bad_pixel_map a = find_bad_pixels(&dark, 1.0, nullptr, one);
        Bad_pixel_map b = find_bad_pixels(&dark, 1.0, nullptr, many);
        test::check(a.flags == b.flags && a.hot == b.hot,
            "detection: 1 thread and 7 agree");
        Image ia = dark;
        Image ib = dark;
        repair_bad_pixels(ia, a, one);
        repair_bad_pixels(ib, b, many);
        test::check(ia.pixels == ib.pixels && a.flags == b.flags,
            "repair: 1 thread and 7 agree");
    }

    // ---- refusals ----
    {
        bool threw = false;
        try {
            find_bad_pixels(nullptr, 1.0, nullptr, opts);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "no masters is refused");
        Image a = filled(10, 10, 1.0f);
        Image b = filled(10, 11, 1.0f);
        threw = false;
        try {
            find_bad_pixels(&a, 1.0, &b, opts);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "masters of differing size are refused");
        Bad_pixel_map map = find_bad_pixels(&a, 1.0, nullptr, opts);
        threw = false;
        try {
            repair_bad_pixels(b, map, opts);
        } catch (const std::runtime_error &e) {
            threw = std::string(e.what()).find("10 x 11") !=
                std::string::npos;
        }
        test::check(threw, "a map of another size is refused, naming both");
    }

    // ---- the map as a file ----
    {
        const std::string path = test::temp_path("mask.fits");
        std::vector<unsigned char> bytes = {0, 1, 2, 4, 8, 9, 0, 0, 3, 0,
            0, 5};
        Card note;
        note.key = "HOTADU";
        note.value = "100";
        write_fits_bytes(path, 4, 3, bytes, {note}, {"a test map"});
        const Fits_frame back = read_fits(path, true);
        bool same = back.image.width == 4 && back.image.height == 3;
        for (std::size_t i = 0; same && i < bytes.size(); ++i) {
            same = back.image.pixels[i] == static_cast<float>(bytes[i]);
        }
        test::check(same, "a map written as 8-bit FITS reads back exactly");
        test::check(back.header.number("BITPIX").value_or(0) == 8.0 &&
            back.header.number("HOTADU").value_or(0) == 100.0,
            "as 1 byte per pixel, with its cards");
        bool threw = false;
        try {
            write_fits_bytes(path, 5, 3, bytes, {}, {});
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a byte count that does not fit is refused");
        std::remove(path.c_str());
    }
    return test::test_result();
}
