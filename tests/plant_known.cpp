// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          plant_known.cpp
// Purpose:       A helper for the workflow test of 'objectica known
//                --measure'. It copies a solved source table with its
//                frame's time moved, or with 1 invented source added at a
//                stated place on the sky, so that a night of tables with a
//                moving object of known residual can be made from 1 table.
//                Not part of the program.
// Created:       2026-12-12
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "fits_file.hpp"
#include "projection.hpp"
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

}  // namespace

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
            "       plant_known expect <known.fits> <column> <row> <value> "
            "<tolerance>\n");
        return EXIT_FAILURE;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "plant_known: %s\n", e.what());
        return EXIT_FAILURE;
    }
}
