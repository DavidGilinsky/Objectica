// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/make_test_frames.cpp
// Purpose:       Writes a small set of invented frames for the command-line
//                workflow test: darks, flats, a bias-level frame and lights
//                of one sequence. Usage: make_test_frames <folder>.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "fits_file.hpp"
#include "fits_fixture.hpp"
#include "synth_frame.hpp"

namespace {

std::vector<test::Fixture_card>
cards(const std::string &type, double exposure, const std::string &date)
{
    return {
        test::text_card("IMAGETYP", type),
        test::text_card("INSTRUME", "Test Camera"),
        test::text_card("TELESCOP", "Test Scope"),
        test::text_card("DATE-OBS", date),
        test::text_card("BAYERPAT", "RGGB"),
        test::text_card("FILTER", "CLEAR"),
        test::text_card("OBJECT", "Test Field"),
        test::number_card("EXPTIME", exposure),
        test::number_card("GAIN", 100.0),
        test::number_card("OFFSET", 50.0),
        test::number_card("XBINNING", 1.0),
        test::number_card("CCD-TEMP", 0.0),
        test::number_card("FOCALLEN", 500.0),
        test::number_card("XPIXSZ", 3.76),
    };
}

}  // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: make_test_frames <folder>\n");
        return 1;
    }
    namespace fs = std::filesystem;
    const std::string root = argv[1];
    for (const char *sub : {"dark", "flat", "light"}) {
        fs::create_directories(root + "/" + sub);
    }
    // The fixture writes pixel (x, y) as base + 100 y + x. Sizes are small,
    // so values stay well inside 16 bits.
    for (int i = 0; i < 12; ++i) {
        char name[64];
        std::snprintf(name, sizeof name, "/dark/dark_%02d.fits", i);
        test::write_fits(root + name, 8, 6, USHORT_IMG, false, 500.0 + i % 3,
            cards("Dark", 60.0, "2026-03-01T03:00:00.000"));
        std::snprintf(name, sizeof name, "/flat/flat_%02d.fits", i);
        test::write_fits(root + name, 8, 6, USHORT_IMG, false,
            20000.0 + 10 * i, cards("Flat", 2.0, "2026-03-01T13:00:00.000"));
    }
    for (int i = 0; i < 3; ++i) {
        char name[64];
        char date[40];
        std::snprintf(name, sizeof name, "/light/light_%02d.fits", i);
        std::snprintf(date, sizeof date, "2026-03-02T04:%02d:00.000", 10 * i);
        test::write_fits(root + name, 8, 6, USHORT_IMG, false, 3000.0,
            cards("Light", 60.0, date));
    }

    // A frame with something in it for `extract`: 20 stars about 100 times
    // above the noise on an RGGB mosaic, drawn by the synthetic generator.
    synth::Options o;
    o.width = 512;
    o.height = 512;
    std::vector<synth::Star> stars;
    for (int i = 0; i < 20; ++i) {
        synth::Star s;
        s.x = 60.3 + 97.0 * (i % 5);
        s.y = 70.6 + 120.0 * (i / 5);
        s.flux = 1.0e5;
        stars.push_back(s);
    }
    objectica::Card pattern;
    pattern.key = "BAYERPAT";
    pattern.value = "RGGB";
    pattern.is_string = true;
    objectica::write_fits_float(root + "/stars.fits",
        synth::make_frame(o, stars), objectica::Header(), {pattern}, {});
    return 0;
}
