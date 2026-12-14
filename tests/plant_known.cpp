// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          plant_known.cpp
// Purpose:       A helper for the workflow test of 'objectica known
//                --measure'. It copies a solved source table with its
//                frame's time moved, or with 1 invented source added at a
//                stated place on the sky, so that a night of tables with a
//                moving object of known residual can be made from 1 table.
//                It also writes an invented KNOWN table outright, so that
//                'objectica report' is tested where JPL's files are not,
//                and draws a source into a copy of a frame's pixels, so
//                that measuring from the frames is tested.
//                Not part of the program.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.4.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "fits_file.hpp"
#include "projection.hpp"
#include "synth_frame.hpp"
#include "utc_time.hpp"
#include "wcs_cards.hpp"

using namespace objectica;

namespace {

// The header again with DATE-OBS moved by so many seconds.
Header
retimed(const Header &header, double seconds)
{
    Header out;
    for (Card card : header.cards()) {
        if (card.key == "DATE-OBS") {
            const auto when = parse_utc(card.value);
            if (!when) {
                throw std::runtime_error("DATE-OBS is not a time");
            }
            card.value = format_utc(add_seconds(*when, seconds), 3);
            card.raw.clear();
        }
        out.add(card);
    }
    return out;
}

// A KNOWN table as 'known --measure -o' writes one, with what a report
// reads: `objects` numbered objects from (`first`), each on `nights` nights 2
// days apart with `each` positions 10 minutes apart, all found, kept and
// judged, from a rig named Test-Rig. Each moved 2.5 arcseconds during its
// exposure under stars 3.3 wide, and was fitted as that trail unless
// `as_trails` is false. Every value is invented.
Fits_table
invented_known(int objects, int nights, int each, bool near_earth,
    int first, bool as_trails)
{
    Fits_table table;
    table.name = "KNOWN";
    const char *k_text[] = {"OBJECT", "NAME", "FRAME", "UTC", "OUTCOME",
        "RIG", "CATALOG", "BAND"};
    const char *k_numbers[] = {"RA", "DEC", "SIGMA_RA", "SIGMA_DEC", "MAG",
        "SIGMA_MAG", "KEPT", "JUDGED", "EXPTIME", "RMSFIT", "NSTARS",
        "PRED_V", "NEO", "NUMBERED", "TIMESUS", "RATE", "TRAILED",
        "SEEING"};
    for (const char *name : k_text) {
        Table_column column;
        column.name = name;
        column.is_text = true;
        table.columns.push_back(column);
    }
    for (const char *name : k_numbers) {
        Table_column column;
        column.name = name;
        table.columns.push_back(column);
    }
    const Utc_time start = *parse_utc("2026-01-02T03:04:05.674");
    for (int o = 0; o < objects; ++o) {
        char packed[16];
        std::snprintf(packed, sizeof packed, "%05d", first + o);
        for (int n = 0; n < nights; ++n) {
            for (int k = 0; k < each; ++k) {
                const Utc_time when = add_seconds(start,
                    2.0 * 86400.0 * n + 600.0 * k);
                const std::string words[] = {packed,
                    "(" + std::to_string(first + o) + ")",
                    "frame_" + std::to_string(n) + "_" + std::to_string(k) +
                    ".fits", format_utc(when, 6), "found", "Test-Rig",
                    "Gaia3E", "Gaia G"};
                for (int c = 0; c < 8; ++c) {
                    table.columns[static_cast<std::size_t>(c)].text
                        .push_back(words[c]);
                }
                const double numbers[] = {10.0 + o + 0.5 * n + 0.001 * k,
                    20.0 + 0.0005 * k, 0.137, 0.212, 17.4567, 0.0832, 1.0,
                    1.0, 300.0, 0.0412, 2345.0, 17.2,
                    near_earth ? 1.0 : 0.0, 1.0, 0.0, 0.5,
                    as_trails ? 1.0 : 0.0, 3.3};
                for (int c = 0; c < 18; ++c) {
                    table.columns[static_cast<std::size_t>(8 + c)].values
                        .push_back(numbers[c]);
                }
            }
        }
    }
    return table;
}

}  // namespace

// Does what the first argument names (retime, plant, crop, draw, known or
// expect) with the arguments the usage text lists, and fails with that text
// for anything else.
int
main(int argc, char **argv)
{
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "retime" && argc == 5) {
            Header header;
            const Fits_table table =
                read_fits_table(argv[2], "SOURCES", header);
            write_fits_table(argv[3], retimed(header, std::atof(argv[4])),
                {}, {}, table);
            return EXIT_SUCCESS;
        }
        if (mode == "plant" && (argc == 8 || argc == 9)) {
            // An optional last word makes the source one to set aside.
            const std::string kind = argc == 9 ? argv[8] : "";
            Header header;
            Fits_table table = read_fits_table(argv[2], "SOURCES", header);
            const double cos_dec =
                std::cos(std::atof(argv[5]) * 3.14159265358979323846 / 180.0);
            const double ra = std::atof(argv[4]) +
                std::atof(argv[6]) / 3600.0 / cos_dec;
            const double dec = std::atof(argv[5]) + std::atof(argv[7]) / 3600.0;
            const auto wcs = wcs_from_header(header);
            double x = 0.0;
            double y = 0.0;
            if (!wcs || !sky_to_pixel(*wcs, ra, dec, x, y)) {
                throw std::runtime_error("the table has no solution, or "
                    "the place is not on its projection");
            }
            for (Table_column &column : table.columns) {
                // A source like the table's first, but at the place asked
                // for, well measured, on no star and with no flag.
                double value = column.values.empty() ? 0.0 : column.values[0];
                if (column.name == "x") {
                    value = x;
                } else if (column.name == "y") {
                    value = y;
                } else if (column.name == "RA") {
                    value = ra;
                } else if (column.name == "DEC") {
                    value = dec;
                } else if (column.name == "SIGMA_RA" ||
                    column.name == "SIGMA_DEC") {
                    value = 0.05;
                } else if (column.name == "MAG") {
                    value = 15.0;
                } else if (column.name == "SIGMA_MAG") {
                    value = 0.02;
                } else if (column.name == "flags") {
                    value = kind == "blended" ? 8.0 : 0.0;
                } else if (column.name == "STAR_G") {
                    value = kind == "star" ? 14.0 : std::nan("");
                } else if (column.name == "STAR_DRA" ||
                    column.name == "STAR_DDEC") {
                    value = kind == "star" ? 0.0 : std::nan("");
                }
                column.values.push_back(value);
            }
            write_fits_table(argv[3], header, {}, {}, table);
            return EXIT_SUCCESS;
        }
        if (mode == "crop" && argc == 6) {
            // The same table said to come from a smaller frame.
            Header header;
            const Fits_table table =
                read_fits_table(argv[2], "SOURCES", header);
            Header out;
            for (Card card : header.cards()) {
                if (card.key == "OBJWIDTH" || card.key == "OBJHEIGH") {
                    card.value = card.key == "OBJWIDTH" ? argv[4] : argv[5];
                    card.raw.clear();
                }
                out.add(card);
            }
            write_fits_table(argv[3], out, {}, {}, table);
            return EXIT_SUCCESS;
        }
        if (mode == "draw" && argc == 7) {
            // A copy of a frame with 1 more star in its pixels, of the
            // synthetic frames' own shape and with no noise of its own.
            Fits_frame frame = read_fits(argv[2], true);
            synth::Options options;
            options.width = frame.image.width;
            options.height = frame.image.height;
            options.sky = 0.0;
            options.noise = false;
            synth::Star star;
            star.x = std::atof(argv[4]);
            star.y = std::atof(argv[5]);
            star.flux = std::atof(argv[6]);
            const Image added = synth::make_frame(options, {star});
            for (std::size_t i = 0; i < frame.image.pixels.size(); ++i) {
                frame.image.pixels[i] += added.pixels[i];
            }
            write_fits_float(argv[3], frame.image, frame.header, {}, {});
            return EXIT_SUCCESS;
        }
        if (mode == "known" && argc >= 7 && argc <= 9) {
            write_fits_table(argv[2], Header(), {}, {},
                invented_known(std::atoi(argv[3]), std::atoi(argv[4]),
                std::atoi(argv[5]), std::atoi(argv[6]) != 0,
                argc >= 8 ? std::atoi(argv[7]) : 1000,
                !(argc == 9 && std::string(argv[8]) == "stars")));
            return EXIT_SUCCESS;
        }
        if (mode == "expect" && argc == 7) {
            // 1 number of a KNOWN table against what it should be.
            Header header;
            const Fits_table table =
                read_fits_table(argv[2], "KNOWN", header);
            const Table_column *column = table.column(argv[3]);
            const std::size_t row =
                static_cast<std::size_t>(std::atol(argv[4]));
            if (column == nullptr || column->is_text ||
                row >= column->values.size()) {
                throw std::runtime_error("no such number in the table");
            }
            const double got = column->values[row];
            if (!(std::fabs(got - std::atof(argv[5])) <=
                std::atof(argv[6]))) {
                std::fprintf(stderr, "plant_known: %s[%zu] is %.6f, not "
                    "%s\n", argv[3], row, got, argv[5]);
                return EXIT_FAILURE;
            }
            return EXIT_SUCCESS;
        }
        std::fprintf(stderr, "usage: plant_known retime <in> <out> "
            "<seconds>\n       plant_known plant <in> <out> <ra> <dec> "
            "<d_ra arcsec> <d_dec arcsec> [star|blended]\n"
            "       plant_known crop <in> <out> <width> <height>\n"
            "       plant_known draw <frame in> <frame out> <x> <y> "
            "<flux>\n"
            "       plant_known known <out.fits> <objects> <nights> "
            "<positions a night> <near-Earth: 0 or 1> [first number "
            "[stars]]\n"
            "       plant_known expect <known.fits> <column> <row> <value> "
            "<tolerance>\n");
        return EXIT_FAILURE;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "plant_known: %s\n", e.what());
        return EXIT_FAILURE;
    }
}
