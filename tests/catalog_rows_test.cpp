// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/catalog_rows_test.cpp
// Purpose:       Tests reading a catalog table as a query service returns it
//                and writing it back. Every value is invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "catalog_rows.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when parse_catalog_csv refuses the text with a message that holds
// expect.
bool
throws(const std::string &text, const std::string &expect)
{
    try {
        parse_catalog_csv(text);
    } catch (const std::runtime_error &e) {
        return std::string(e.what()).find(expect) != std::string::npos;
    }
    return false;
}

// A table with columns in another order, an extra column, empty and null fields
// and a Windows line end parses into 2 stars with the right values, and rows
// written and read back keep every digit.
void
test_parse()
{
    // Columns in another order, with one Objectica does not ask for, a
    // star with no proper motion or color, and Windows line ends on one
    // row.
    const std::string text =
        "ra,dec,source_id,extra,ra_error,dec_error,pmra,pmdec,pmra_error,"
        "pmdec_error,ref_epoch,phot_g_mean_mag,phot_bp_mean_mag,"
        "phot_rp_mean_mag,ruwe,duplicated_source\n"
        "50.125,20.25,1234567890123456789,x,0.03,0.04,1.5,-2.5,0.05,0.06,"
        "2016.0,14.25,14.75,13.5,1.02,false\r\n"
        "50.5,20.75,42,y,0.3,0.4,,,,,2016.0,19.5,,null,,\"true\"\n";
    const std::vector<Catalog_row> rows = parse_catalog_csv(text);
    test::check_eq(rows.size(), std::size_t(2), "2 stars");
    if (rows.size() != 2) {
        return;
    }
    test::check(rows[0].source_id == 1234567890123456789LL,
        "a 19-digit identifier is kept whole");
    test::check(rows[0].ra_deg == 50.125 && rows[0].dec_deg == 20.25 &&
        rows[0].pm_ra_mas_yr == 1.5 && rows[0].pm_dec_mas_yr == -2.5 &&
        rows[0].g_mag == 14.25 && rows[0].rp_mag == 13.5 &&
        rows[0].ruwe == 1.02 && !rows[0].duplicated, "first star's values");
    test::check(std::isnan(rows[1].pm_ra_mas_yr) &&
        std::isnan(rows[1].bp_mag) && std::isnan(rows[1].rp_mag) &&
        std::isnan(rows[1].ruwe), "empty and null fields are not numbers");
    test::check(rows[1].duplicated, "the duplicated mark");

    const std::vector<Catalog_row> again =
        parse_catalog_csv(write_catalog_csv(rows));
    test::check(again.size() == 2 &&
        again[0].source_id == rows[0].source_id &&
        again[0].ra_deg == rows[0].ra_deg &&
        again[0].ruwe == rows[0].ruwe &&
        std::isnan(again[1].pm_dec_mas_yr) && again[1].duplicated,
        "written and read back unchanged");

    // Awkward numbers survive the round trip exactly.
    std::vector<Catalog_row> one(1);
    one[0].ra_deg = 35.640000000000001;
    one[0].dec_deg = -0.1 / 3.0;
    one[0].g_mag = 17.123456;
    const std::vector<Catalog_row> back =
        parse_catalog_csv(write_catalog_csv(one));
    test::check(back.size() == 1 && back[0].ra_deg == one[0].ra_deg &&
        back[0].dec_deg == one[0].dec_deg && back[0].g_mag == one[0].g_mag,
        "every digit kept");
}

// An empty answer, a table lacking columns, an error page, a field that is not
// a number, a short row and a star with no position are each refused with a
// message saying so. Column names alone give no stars.
void
test_refusals()
{
    test::check(throws("", "empty"), "an empty answer");
    test::check(throws("source_id,ra,dec\n1,2,3\n", "no column named"),
        "a table lacking columns");
    test::check(throws("<VOTABLE><INFO name=\"QUERY_STATUS\" "
        "value=\"ERROR\">\n", "no column named"),
        "an error page is not a table");
    const std::string header = std::string(k_gaia_columns) + "\n";
    test::check(throws(header + "1,50.0,abc,0,0,0,0,0,0,2016.0,14,14,14,1,"
        "false\n", "line 2"), "a field that is not a number, by line");
    test::check(throws(header + "1,50.0\n", "too few fields"),
        "a short row");
    test::check(throws(header + "1,,20.0,0,0,0,0,0,0,2016.0,14,14,14,1,"
        "false\n", "no position"), "a star with no position");
    test::check_eq(parse_catalog_csv(header).size(), std::size_t(0),
        "column names alone are an empty field of sky");
}

}  // namespace

// Runs the tests of reading and writing catalog rows as CSV. Takes no
// arguments.
int
main()
{
    test_parse();
    test_refusals();
    return test::test_result();
}
