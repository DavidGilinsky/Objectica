// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/make_test_frames.cpp
// Purpose:       Writes a small set of invented frames for the command-line
//                workflow test: darks, flats, a bias-level frame and lights
//                of one sequence, a star frame, and a frame of an invented
//                star field with the catalog cache that holds the field.
//                Usage: make_test_frames <folder>.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "catalog_cache.hpp"
#include "fits_file.hpp"
#include "fits_fixture.hpp"
#include "grappa_fixture.hpp"
#include "nina_fixture.hpp"
#include "synth_frame.hpp"
#include "synth_sky.hpp"

namespace {

// The header cards every invented frame shares (camera, scope, RGGB pattern,
// filter, gain, focal length in mm, pixel size in microns), with the frame
// type, exposure in seconds and DATE-OBS given.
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

// Writes the invented frames, the catalog cache and the GRAPPA3E folder under
// the folder named by the 1 argument.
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

    // A frame of an invented star field for `solve`, and the catalog cache
    // holding that field. The frame is turned 20 degrees, its header
    // points 0.05 degree off, and its stated focal length gives a scale
    // 0.7% from the true 1.54 arcseconds a pixel.
    std::mt19937 rng(2026);
    const double field_ra = 80.0;
    const double field_dec = 25.0;
    std::vector<objectica::Reference_star> sky =
        synth::make_stars(rng, field_ra, field_dec, 0.45, 500);
    for (std::size_t i = 0; i < sky.size(); ++i) {
        sky[i].g_mag = 10.0 + 5.0 * static_cast<double>(i) /
            static_cast<double>(sky.size());
    }
    synth::Options field;
    field.width = 1024;
    field.height = 768;
    const objectica::Linear_wcs wcs = synth::make_wcs(field_ra, field_dec,
        static_cast<int>(field.width), static_cast<int>(field.height), 1.54,
        20.0, false);
    std::vector<synth::Star> drawn;
    std::vector<objectica::Catalog_row> rows;
    for (const objectica::Reference_star &star : sky) {
        objectica::Catalog_row row;
        row.source_id = star.source_id;
        row.ra_deg = star.ra_deg;
        row.dec_deg = star.dec_deg;
        row.ra_error_mas = 0.05;
        row.dec_error_mas = 0.05;
        row.pm_ra_error = 0.05;
        row.pm_dec_error = 0.05;
        row.g_mag = star.g_mag;
        row.bp_mag = star.bp_mag;
        row.rp_mag = star.rp_mag;
        row.ruwe = 1.0;
        rows.push_back(row);
        synth::Star s;
        if (objectica::sky_to_pixel(wcs, star.ra_deg, star.dec_deg, s.x,
                s.y) && s.x > 8.0 && s.y > 8.0 && s.x < field.width - 9.0 &&
            s.y < field.height - 9.0) {
            s.flux = 1.0e5 * std::pow(10.0, -0.4 * (star.g_mag - 12.0));
            drawn.push_back(s);
        }
    }
    objectica::Cache_entry entry;
    entry.catalog = "Gaia3";
    entry.ra_deg = field_ra;
    entry.dec_deg = field_dec;
    entry.radius_deg = 0.45;
    entry.faintest = 19.0;
    entry.fetched = "2026-12-11T00:00:00Z";
    entry.origin = "invented by make_test_frames";
    objectica::write_cache_entry(root + "/fieldcat", entry, rows);
    // The same field as a GRAPPA3E folder: 1 file for each square degree
    // the field's cone touches.
    grappa_fixture::write_catalog(root + "/grappa", rows);
    grappa_fixture::fill_zones(root + "/grappa", field_ra, field_dec, 0.6);
    const auto number = [](const char *key, const std::string &value) {
        objectica::Card card;
        card.key = key;
        card.value = value;
        return card;
    };
    objectica::Card date;
    date.key = "DATE-OBS";
    date.value = "2026-03-02T04:00:00.000";
    date.is_string = true;
    objectica::write_fits_float(root + "/field.fits",
        synth::make_frame(field, drawn), objectica::Header(),
        {pattern, date, number("EXPTIME", "60.0"), number("RA", "80.04"),
        number("DEC", "25.03"), number("FOCALLEN", "500.0"),
        number("XPIXSZ", "3.76"), number("XBINNING", "1")}, {});
    // An invented N.I.N.A. template, for 'objectica nina'.
    std::FILE *nina = std::fopen((root + "/nina_template.json").c_str(), "w");
    if (nina == nullptr) {
        return 1;
    }
    const std::string text = nina_fixture::template_text();
    std::fwrite(text.data(), 1, text.size(), nina);
    std::fclose(nina);
    return 0;
}
