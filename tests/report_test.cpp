// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/report_test.cpp
// Purpose:       Tests of building a report: which positions go in, how
//                each is printed, the header from the observatory file,
//                and the rules of an observatory code application.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// argv[1] is config/ades_values.json. The place, the people and the
// telescope are invented. The schema test runs only when
// OBJ_TEST_ADES_XSD names the MPC's submit.xsd.
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "ades.hpp"
#include "ades_check.hpp"
#include "designation.hpp"
#include "report.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when f throws a std::exception.
template <typename F>
bool
throws(F &&f)
{
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

const char *k_observatory = R"({
  "report": {"submitter": "E. X. Ample", "observers": ["E. X. Ample"],
    "measurers": ["E. X. Ample", "A. N. Other"],
    "position_source": "GPS"},
  "sites": [{"name": "Example Ridge", "latitude_deg": 31.5,
    "longitude_deg": -111.25, "elevation_m": 700.4}],
  "rigs": [
    {"name": "Refractor-A", "site": "Example Ridge",
     "time": {"random_uncertainty_s": 0.1,
       "systematic_uncertainty_s": 0.5},
     "telescope": {"design": "Refractor", "aperture_m": 0.15,
       "f_ratio": 8.5, "detector": "CMOS", "mode": "CMO"}},
    {"name": "Bare", "site": "Example Ridge"},
    {"name": "Second", "telescope": {"design": "Reflector",
       "aperture_m": 0.2, "detector": "CCD", "mode": "CCD"}}
  ]
})";

// A position of a numbered near-Earth object for a report, measured from the
// rig Refractor-A at the UTC and right ascension (degrees) given, with
// invented values for the rest and a trail of 2.5 arcseconds fitted as a
// trail.
Report_position
position(const std::string &packed, const std::string &utc, double ra)
{
    Report_position p;
    p.packed = packed;
    p.frame = "frame.fits";
    p.rig = "Refractor-A";
    p.catalog = "Gaia3E";
    p.band = "Gaia G";
    p.when = *parse_utc(utc);
    p.ra_deg = ra;
    p.dec_deg = 20.0;
    p.sigma_ra_arcsec = 0.137;
    p.sigma_dec_arcsec = 0.212;
    p.mag = 17.4567;
    p.sigma_mag = 0.0832;
    p.exposure_s = 300.0;
    p.rms_fit_arcsec = 0.0412;
    p.stars = 2345;
    p.predicted_v = 17.2;
    p.near_earth = true;
    p.numbered = true;
    // 0.5 arcsecond a minute for 300 s under stars 3.3 arcseconds wide: a
    // trail of 0.76 star width, fitted as one.
    p.trail_arcsec = 2.5;
    p.seeing_arcsec = 3.3;
    p.fitted_as_trail = true;
    return p;
}

// A UTC time of January 2026 as text: the day and minute given, at 03 hours
// and 05.674 seconds.
std::string
clock_time(int day, int minute)
{
    char text[40];
    std::snprintf(text, sizeof text, "2026-01-%02dT03:%02d:05.674", day,
        minute);
    return text;
}

// `objects` numbered near-Earth asteroids on 2 nights, 2 days apart,
// `each` positions a night, 10 minutes apart.
std::vector<Report_position>
application_positions(int objects, int each)
{
    std::vector<Report_position> out;
    for (int o = 0; o < objects; ++o) {
        const std::string packed = *pack_number(1000 + o);
        for (int night = 0; night < 2; ++night) {
            for (int k = 0; k < each; ++k) {
                out.push_back(position(packed,
                    clock_time(2 + 2 * night, 4 + 10 * k),
                    10.0 + o + 0.001 * k + 0.5 * night));
            }
        }
    }
    return out;
}

// How many findings are errors (or warnings, when `error` is false) whose
// text contains `words`.
long
count(const std::vector<Ades_finding> &findings, bool error,
    const std::string &words)
{
    long n = 0;
    for (const Ades_finding &f : findings) {
        if (f.error == error && f.text.find(words) != std::string::npos) {
            ++n;
        }
    }
    return n;
}

// How many of the findings are errors.
long
errors_in(const std::vector<Ades_finding> &findings)
{
    long n = 0;
    for (const Ades_finding &f : findings) {
        n += f.error ? 1 : 0;
    }
    return n;
}

// An invented KNOWN table of 4 rows: 1 found and kept, 1 not found, 1 found
// but dropped, and 1 found and kept but not judged.
Fits_table
known_table()
{
    Fits_table table;
    table.name = "KNOWN";
    const auto words = [&](const char *name,
        std::vector<std::string> values) {
        Table_column c;
        c.name = name;
        c.is_text = true;
        c.text = std::move(values);
        table.columns.push_back(c);
    };
    const auto numbers = [&](const char *name,
        std::vector<double> values) {
        Table_column c;
        c.name = name;
        c.values = std::move(values);
        table.columns.push_back(c);
    };
    const double nan = std::nan("");
    // 4 rows: found and kept; not found; found but dropped; found, kept,
    // but of an object too thin to judge.
    words("OBJECT", {"00433", "00433", "00433", "K14Aa0A"});
    words("FRAME", {"a.fits", "b.fits", "c.fits", "a.fits"});
    words("UTC", {"2026-01-02T03:04:05.674321", "2026-01-02T03:14:05.674",
        "2026-01-02T03:24:05.674", "2026-01-02T03:04:05.674"});
    words("OUTCOME", {"found", "not found", "dropped", "found"});
    words("RIG", {"Refractor-A", "Refractor-A", "Refractor-A",
        "Refractor-A"});
    words("CATALOG", {"Gaia3E", "Gaia3E", "Gaia3E", "Gaia3E"});
    words("BAND", {"Gaia G", "Gaia G", "Gaia G", "Gaia G"});
    numbers("RA", {10.5, nan, 10.6, 11.0});
    numbers("DEC", {20.5, nan, 20.6, 21.0});
    numbers("SIGMA_RA", {0.1, nan, 0.1, 0.1});
    numbers("SIGMA_DEC", {0.2, nan, 0.1, 0.1});
    numbers("MAG", {17.5, nan, 17.5, 18.0});
    numbers("SIGMA_MAG", {0.05, nan, 0.05, 0.1});
    numbers("KEPT", {1, 0, 0, 1});
    numbers("JUDGED", {1, 1, 1, 0});
    numbers("EXPTIME", {300, 300, 300, 300});
    numbers("RMSFIT", {0.04, 0.04, 0.04, 0.04});
    numbers("NSTARS", {2345, 2345, 2345, nan});
    numbers("PRED_V", {11.2, 11.2, 11.2, 19.0});
    numbers("NEO", {1, 1, 1, 0});
    numbers("NUMBERED", {1, 1, 1, 0});
    numbers("TIMESUS", {1, 0, 0, 0});
    numbers("RATE", {0.5, 0.5, 0.5, 0.5});
    numbers("TRAILED", {1, 0, 0, 0});
    numbers("SEEING", {3.3, 3.3, 3.3, 3.3});
    return table;
}

// Of the KNOWN table's 4 rows only the 1 found, kept and judged must come
// out, with every word, number and flag of its row and the trail as rate
// times exposure. A table with no RIG column and a found row with no
// uncertainty are refused.
void
test_from_table()
{
    const std::vector<Report_position> got =
        positions_from_known(known_table(), "known.fits");
    test::check_eq(got.size(), std::size_t(1),
        "only rows found, kept and judged come out");
    if (got.size() == 1) {
        const Report_position &p = got[0];
        test::check(p.packed == "00433" && p.frame == "a.fits" &&
            p.rig == "Refractor-A" && p.catalog == "Gaia3E" &&
            p.band == "Gaia G", "the words of the row");
        test::check_eq(format_utc(p.when, 6),
            std::string("2026-01-02T03:04:05.674321"),
            "the time to the microsecond");
        test::check(p.ra_deg == 10.5 && p.dec_deg == 20.5 &&
            p.sigma_ra_arcsec == 0.1 && p.sigma_dec_arcsec == 0.2 &&
            p.mag == 17.5 && p.sigma_mag == 0.05 && p.exposure_s == 300.0 &&
            p.rms_fit_arcsec == 0.04 && p.stars == 2345 &&
            p.predicted_v == 11.2, "the numbers of the row");
        test::check(p.near_earth && p.numbered && p.suspect_time,
            "the flags of the row");
        test::check(std::fabs(p.trail_arcsec - 2.5) < 1e-12 &&
            p.seeing_arcsec == 3.3 && p.fitted_as_trail,
            "the trail is the rate times the exposure, with the seeing "
            "and how it was fitted");
    }
    // A row marked found but not kept does not come out either, whatever
    // its outcome says.
    Fits_table unkept = known_table();
    for (Table_column &c : unkept.columns) {
        if (c.name == "KEPT") {
            c.values[0] = 0.0;
        }
    }
    test::check_eq(positions_from_known(unkept, "known.fits").size(),
        std::size_t(0), "a found row that was not kept is not reported");
    Fits_table old = known_table();
    old.columns.erase(old.columns.begin() + 4);
    test::check(throws([&] { positions_from_known(old, "known.fits"); }),
        "a table with no RIG column is refused");
    Fits_table broken = known_table();
    broken.columns[9].values[0] = 0.0;
    test::check(throws([&] { positions_from_known(broken, "known.fits"); }),
        "a found row with no uncertainty is refused");
}

// From 3 objects over 2 nights the selection must keep at most 5 positions
// an object a night, spread through the track, leave out a track of 2 and a
// suspect time, order numbered objects first and say what it left out. Also
// holds is_trailed_image to its limits, and trailed images fitted as stars
// to being left out unless asked for.
void
test_select()
{
    Report_options options;
    std::vector<Report_position> in;
    // (433): 12 on night 1, 2 on night 2. (1036): 4 on night 1, 1 with a
    // suspect time. 2014 AA360: 3 on night 2.
    for (int k = 0; k < 12; ++k) {
        in.push_back(position("00433", clock_time(2, 4 + 4 * k), 10.0));
    }
    in.push_back(position("00433", clock_time(4, 4), 10.5));
    in.push_back(position("00433", clock_time(4, 14), 10.5));
    for (int k = 0; k < 5; ++k) {
        in.push_back(position("01036", clock_time(2, 4 + 10 * k), 11.0));
    }
    in.back().suspect_time = true;
    for (int k = 0; k < 3; ++k) {
        in.push_back(position("K14Aa0A", clock_time(4, 4 + 10 * k), 12.0));
    }
    // Out of order on purpose.
    std::swap(in[0], in[20]);
    std::swap(in[3], in[15]);

    const Report_selection got = select_positions(in, options);
    test::check_eq(got.nights, 2L, "2 nights");
    test::check_eq(got.suspect_dropped, 1L, "1 suspect time left out");
    test::check_eq(got.kept.size(), std::size_t(5 + 4 + 3),
        "5 of 12, 4 of 4 and 3 of 3; the 2 on night 2 left out");
    if (got.kept.size() == 12) {
        test::check(got.kept[0].packed == "00433" &&
            got.kept[5].packed == "01036" &&
            got.kept[9].packed == "K14Aa0A",
            "numbered objects by number, then the rest");
        const char *want[] = {"03:04", "03:16", "03:28", "03:36", "03:48"};
        bool spread = true;
        for (int k = 0; k < 5; ++k) {
            spread = spread && format_utc(got.kept[
                static_cast<std::size_t>(k)].when, 0).substr(11, 5) ==
                want[k];
        }
        test::check(spread, "5 of 12 spread through the track, both ends "
            "kept");
        test::check(got.kept[0].night == 0 && got.kept[9].night == 1,
            "each position knows its night");
    }
    long left_out = 0;
    for (const std::string &note : got.notes) {
        left_out += note.find("433: 2 positions on night 2") !=
            std::string::npos ? 1 : 0;
    }
    test::check_eq(left_out, 1L, "what was left out is said");

    options.suspect_times = true;
    options.most_per_night = 0;
    test::check_eq(select_positions(in, options).kept.size(),
        std::size_t(12 + 5 + 3), "no limit, suspect times in");

    // Trailed images fitted as stars are left out unless asked for. What
    // counts as trailed: half a star width, or 1 arcsecond where the
    // stars' width is unknown.
    Report_position p = position("00433", clock_time(2, 4), 10.0);
    test::check(is_trailed_image(p), "0.76 star width is a trailed image");
    p.trail_arcsec = 1.6;
    test::check(!is_trailed_image(p), "0.48 star width is not");
    p.seeing_arcsec = std::nan("");
    test::check(is_trailed_image(p),
        "1.6 arcseconds with the seeing unknown is");
    p.trail_arcsec = 0.9;
    test::check(!is_trailed_image(p), "0.9 arcsecond is not");
    p.trail_arcsec = std::nan("");
    test::check(!is_trailed_image(p), "an unknown trail is not");
    std::vector<Report_position> mixed;
    for (int k = 0; k < 4; ++k) {
        mixed.push_back(position("00433", clock_time(2, 4 + 10 * k), 10.0));
    }
    mixed[1].fitted_as_trail = false;           // trailed, fitted as a star
    mixed[2].fitted_as_trail = false;           // not trailed: a star fit
    mixed[2].trail_arcsec = 0.4;                // is the right one
    Report_options plain;
    Report_selection got_mixed = select_positions(mixed, plain);
    test::check(got_mixed.kept.size() == 3 &&
        got_mixed.star_fits_dropped == 1 && got_mixed.star_fits_kept == 0,
        "1 trailed image fitted as a star is left out; an untrailed star "
        "fit stays");
    plain.star_fits = true;
    got_mixed = select_positions(mixed, plain);
    test::check(got_mixed.kept.size() == 4 &&
        got_mixed.star_fits_dropped == 0 && got_mixed.star_fits_kept == 1,
        "asked for, it is reported and counted");
}

// The application's comment line must give the site's longitude as east, 0
// to 360, in degrees, minutes and seconds to 0.1, the latitude with N or S,
// the height to the meter and the position's source, and refuse an empty
// source.
void
test_comment()
{
    Site site;
    site.latitude_deg = 31.5;
    site.longitude_deg = -111.25;
    site.elevation_m = 700.4;
    test::check_eq(application_comment(site, "GPS"), std::string(
        "Long. 248 45 00.0 E, Lat. 31 30 00.0 N, Alt. 700m, GPS"),
        "west longitude as east, 0 to 360");
    site.latitude_deg = -(12.0 + 34.0 / 60.0 + 56.74 / 3600.0);
    site.longitude_deg = 123.0 + 45.0 / 60.0 + 7.86 / 3600.0;
    site.elevation_m = 122.6;
    test::check_eq(application_comment(site, "a survey"), std::string(
        "Long. 123 45 07.9 E, Lat. 12 34 56.7 S, Alt. 123m, a survey"),
        "seconds to 0.1, south latitude, height to the meter");
    site.latitude_deg = 10.99999999;
    site.longitude_deg = 0.0;
    test::check(application_comment(site, "GPS").find(
        "Long. 0 00 00.0 E, Lat. 11 00 00.0 N") != std::string::npos,
        "rounding carries into the minutes and degrees");
    test::check(throws([&] { application_comment(site, ""); }),
        "no stated source of the position is refused");
}

// A report built from 9 positions must hold the header from the observatory
// file, every field of an observation printed by the ADES rules in the
// schema's order, and pass the rule check and, with OBJ_TEST_ADES_XSD set,
// the MPC's schema. Also covers 2 rigs, an assigned code, digits near the
// pole, the trail note, the band, and what the observatory file must hold.
void
test_build(const Ades_values &values)
{
    const Observatory obs = parse_observatory(k_observatory);
    Report_options options;
    std::vector<Report_position> in;
    for (int k = 0; k < 3; ++k) {
        in.push_back(position("00433", clock_time(2, 4 + 10 * k),
            10.0 + 0.001 * k));
    }
    for (int k = 0; k < 3; ++k) {
        in.push_back(position("00433", clock_time(4, 4 + 10 * k),
            10.5 + 0.001 * k));
    }
    for (int k = 0; k < 3; ++k) {
        in.push_back(position("K14Aa0A", clock_time(4, 4 + 10 * k),
            359.99999999));
        in.back().mag = std::nan("");
        in.back().dec_deg = -0.0000001;
    }
    const Report_selection chosen = select_positions(in, options);
    const Ades_file file = build_ades(chosen.kept, obs, options, false,
        "Objectica 9.9.9");
    test::check_eq(file.blocks.size(), std::size_t(1), "1 rig, 1 block");
    const Ades_block &block = file.blocks[0];
    test::check_eq(*block.group("observatory")->child("mpcCode"),
        std::string("XXX"), "no code assigned: the MPC's placeholder");
    test::check_eq(*block.group("submitter")->child("name"),
        std::string("E. X. Ample"), "the submitter");
    test::check_eq(block.group("measurers")->children.size(),
        std::size_t(2), "both measurers");
    test::check(*block.group("telescope")->child("design") == "Refractor" &&
        *block.group("telescope")->child("aperture") == "0.15" &&
        *block.group("telescope")->child("detector") == "CMOS" &&
        *block.group("telescope")->child("fRatio") == "8.5",
        "the telescope, from the rig");
    test::check_eq(*block.group("software")->child("astrometry"),
        std::string("Objectica 9.9.9"), "the program that measured");
    test::check(block.group("comment") == nullptr,
        "no position in an ordinary report");
    test::check_eq(block.records.size(), std::size_t(9), "9 observations");

    const Ades_record &first = block.records[0];
    const char *k_want[][2] = {{"permID", "433"}, {"trkSub", "trk0001"},
        {"mode", "CMO"}, {"stn", "XXX"},
        {"obsTime", "2026-01-02T03:04:05.67Z"}, {"rmsTime", "0.10"},
        {"ra", "10.000000"}, {"dec", "20.000000"}, {"rmsRA", "0.14"},
        {"rmsDec", "0.21"}, {"astCat", "Gaia3E"}, {"mag", "17.457"},
        {"rmsMag", "0.083"}, {"band", "G"}, {"photCat", "Gaia3E"},
        {"seeing", "3.3"}, {"exp", "300"}, {"rmsFit", "0.04"},
        {"nStars", "2345"}, {"uncTime", "0.50"}, {"notes", "t"}};
    test::check_eq(first.fields.size(), std::size_t(21),
        "21 fields in a full observation");
    for (std::size_t i = 0; i < first.fields.size() && i < 21; ++i) {
        test::check(first.fields[i].first == k_want[i][0] &&
            first.fields[i].second == k_want[i][1], std::string("field ") +
            k_want[i][0] + " is " + k_want[i][1] + " (got " +
            first.fields[i].first + " " + first.fields[i].second + ")");
    }
    test::check_eq(block.records[3].get("trkSub"), std::string("trk0002"),
        "the second night of an object is another tracklet");
    const Ades_record &last = block.records[8];
    test::check(last.get("provID") == "2014 AA360" &&
        last.find("permID") == nullptr && last.find("trkSub") == nullptr,
        "an unnumbered object on 1 night: its provisional designation "
        "alone");
    test::check(last.find("mag") == nullptr && last.find("band") ==
        nullptr && last.find("photCat") == nullptr &&
        last.find("rmsMag") == nullptr,
        "no magnitude, none of its group");
    test::check_eq(last.get("ra"), std::string("0.000000"),
        "a right ascension that rounds to 360 is 0");
    test::check_eq(last.get("dec"), std::string("0.000000"),
        "a declination that rounds to 0 has no sign");

    // The order of every record is the schema's.
    bool ordered = true;
    const std::vector<std::string> &order = ades_optical_order();
    for (const Ades_record &r : block.records) {
        long before = -1;
        for (const auto &f : r.fields) {
            const long at = std::find(order.begin(), order.end(), f.first) -
                order.begin();
            ordered = ordered && at > before &&
                at < static_cast<long>(order.size());
            before = at;
        }
    }
    test::check(ordered, "fields in the schema's order");

    const std::vector<Ades_finding> found = check_ades_rules(file, values);
    test::check_eq(found.size(), std::size_t(0), "the file built passes "
        "the rules with no warning" + (found.empty() ? std::string() :
        ": " + found.front().text));
    test::check_eq(write_ades_xml(read_ades_psv(write_ades_psv(file))),
        write_ades_xml(file), "its PSV stands for the same XML");
    const char *schema = std::getenv("OBJ_TEST_ADES_XSD");
    if (schema != nullptr && *schema != '\0') {
        const std::vector<std::string> refused =
            check_ades_schema(write_ades_xml(file), schema);
        test::check(refused.empty(), "the file built passes the MPC's "
            "schema" + (refused.empty() ? std::string() : ": " +
            refused.front()));
    } else {
        std::cout << "schema test skipped: OBJ_TEST_ADES_XSD is not set\n";
    }

    // A tiny uncertainty is floored, not printed as 0 or with 5 digits.
    std::vector<Report_position> fine = {chosen.kept[0], chosen.kept[1],
        chosen.kept[2]};
    fine[0].sigma_ra_arcsec = 0.00002;
    test::check_eq(build_ades(fine, obs, options, false, "")
        .blocks[0].records[0].get("rmsRA"), std::string("0.0010"),
        "an uncertainty under 0.001 arcsecond is reported as 0.001");
    test::check(build_ades(fine, obs, options, false, "").blocks[0]
        .group("software") == nullptr, "no program named, no software "
        "group");

    // An assigned code, and 2 rigs.
    Observatory coded = obs;
    coded.report.mpc_code = "Z99";
    std::vector<Report_position> two = fine;
    for (int k = 0; k < 3; ++k) {
        two.push_back(position("01036", clock_time(2, 4 + 10 * k), 30.0));
        two.back().rig = "Second";
    }
    const Ades_file both = build_ades(two, coded, options, false, "");
    test::check_eq(both.blocks.size(), std::size_t(2), "a block for each "
        "rig");
    test::check(both.blocks.size() == 2 &&
        both.blocks[1].records[0].get("stn") == "Z99" &&
        both.blocks[1].records[0].get("mode") == "CCD" &&
        *both.blocks[1].group("telescope")->child("design") ==
        "Reflector" && both.blocks[1].records[0].find("rmsTime") ==
        nullptr, "the second rig's own telescope, mode and no time "
        "uncertainty it did not state");

    // At declination 80 an uncertainty of 0.14 arcsecond on the sky is
    // 0.81 arcsecond of right ascension as an angle, so right ascension
    // takes 5 decimals where declination takes 6.
    std::vector<Report_position> high = fine;
    high[0].sigma_ra_arcsec = 0.137;
    high[0].dec_deg = 80.0;
    high[0].ra_deg = 123.4567891;
    const Ades_record polar =
        build_ades(high, obs, options, false, "").blocks[0].records[0];
    test::check(polar.get("ra") == "123.45679" &&
        polar.get("dec") == "80.000000" && polar.get("rmsRA") == "0.14",
        "right ascension's digits allow for the cosine of declination "
        "(got " + polar.get("ra") + " " + polar.get("dec") + ")");

    // An image that did not trail carries no note, and an unknown seeing
    // no seeing.
    std::vector<Report_position> round = fine;
    round[0].trail_arcsec = 0.3;
    round[0].seeing_arcsec = std::nan("");
    const Ades_record still =
        build_ades(round, obs, options, false, "").blocks[0].records[0];
    test::check(still.find("notes") == nullptr &&
        still.find("seeing") == nullptr,
        "no trail, no note; no seeing known, none reported");

    // The band is the MPC's code for the scale, and no other scale is
    // guessed at.
    test::check_eq(mpc_band("Gaia G"), std::string("G"),
        "Gaia G is the MPC's band G");
    std::vector<Report_position> odd = fine;
    odd[0].band = "my own";
    test::check(throws([&] { build_ades(odd, obs, options, false, ""); }),
        "a brightness scale with no MPC band is refused");
    odd[0].band.clear();
    test::check(build_ades(odd, obs, options, false, "").blocks[0]
        .records[0].find("mag") == nullptr,
        "no scale named, no magnitude reported");

    // What the observatory file must hold.
    std::vector<Report_position> bare = fine;
    bare[0].rig = bare[1].rig = bare[2].rig = "Bare";
    test::check(throws([&] { build_ades(bare, obs, options, false, ""); }),
        "a rig with no telescope described is refused");
    bare[0].rig = bare[1].rig = bare[2].rig = "Unknown";
    test::check(throws([&] { build_ades(bare, obs, options, false, ""); }),
        "a rig the observatory file does not have is refused");
    Observatory nobody = obs;
    nobody.report.submitter.clear();
    test::check(throws([&] {
        build_ades(fine, nobody, options, false, "");
    }), "no submitter is refused");
    std::vector<Report_position> placeless = two;
    test::check(throws([&] {
        build_ades(placeless, obs, options, true, "");
    }), "an application from a rig with no site is refused");
}

// 10 numbered near-Earth asteroids on 2 nights with 3 positions each must
// pass the application's rules and carry the comment line. Each fault (too
// few objects, not near-Earth, too bright, 1 night, no magnitude,
// unnumbered, 2 positions on a night, an assigned code) must be an error,
// and more than 5 a night or nights far apart a warning. Also checks where
// each object is said to stand.
void
test_application(const Ades_values &values)
{
    const Observatory obs = parse_observatory(k_observatory);
    Report_options options;
    const auto run = [&](std::vector<Report_position> in, bool as_application,
        const Observatory &observatory) {
        const Report_selection chosen = select_positions(in, options);
        const Ades_file file = build_ades(chosen.kept, observatory, options,
            as_application, "");
        return std::make_pair(file, check_application(file, chosen.kept));
    };
    const auto good = run(application_positions(10, 3), true, obs);
    test::check_eq(good.second.size(), std::size_t(0),
        "10 objects, 2 nights, 3 positions each: nothing to say" +
        (good.second.empty() ? std::string() : ": " +
        good.second.front().text));
    test::check_eq(*good.first.blocks[0].group("comment")->child("line"),
        std::string("Long. 248 45 00.0 E, Lat. 31 30 00.0 N, Alt. 700m, "
        "GPS"), "the comment line with the site's position");
    test::check_eq(errors_in(check_ades_rules(good.first, values)), 0L,
        "and the ordinary rules hold too");
    test::check_eq(good.first.blocks[0].records.size(), std::size_t(60),
        "60 observations");

    struct Case {
        const char *what;
        int objects;
        std::function<void(std::vector<Report_position> &)> change;
        const char *words;
    };
    const std::vector<Case> cases = {
        {"9 objects", 9, [](std::vector<Report_position> &) {},
            "9 objects meet the rules"},
        {"1 of 10 not a near-Earth asteroid", 10,
            [](std::vector<Report_position> &p) {
                for (int i = 0; i < 6; ++i) {
                    p[static_cast<std::size_t>(i)].near_earth = false;
                }
            }, "1000 is not a near-Earth asteroid"},
        {"1 of 10 brighter than 16", 10,
            [](std::vector<Report_position> &p) {
                p[4].predicted_v = 15.9;
            }, "1000 is predicted at V 15.9"},
        {"1 of 10 with no predicted magnitude", 10,
            [](std::vector<Report_position> &p) {
                for (int i = 0; i < 6; ++i) {
                    p[static_cast<std::size_t>(i)].predicted_v =
                        std::nan("");
                }
            }, "1000 has no predicted magnitude"},
        {"1 of 10 on 1 night", 10,
            [](std::vector<Report_position> &p) {
                p.erase(p.begin() + 3, p.begin() + 6);
            }, "1000 is here on 1 night"},
        {"1 of 10 with no magnitude on a night", 10,
            [](std::vector<Report_position> &p) {
                for (int i = 3; i < 6; ++i) {
                    p[static_cast<std::size_t>(i)].mag = std::nan("");
                }
            }, "1000 has no magnitude on a night"},
        {"1 of 10 unnumbered", 10,
            [](std::vector<Report_position> &p) {
                for (int i = 0; i < 6; ++i) {
                    p[static_cast<std::size_t>(i)].packed = "K14Aa0A";
                    p[static_cast<std::size_t>(i)].numbered = false;
                }
            }, "2014 AA360 is not numbered"},
    };
    for (const Case &c : cases) {
        std::vector<Report_position> in =
            application_positions(c.objects, 3);
        c.change(in);
        const auto got = run(in, true, obs);
        test::check(count(got.second, true, c.words) == 1,
            std::string(c.what) + " is an error");
        if (c.objects == 10) {
            test::check(count(got.second, true, "9 objects meet the rules")
                == 1, std::string(c.what) + " leaves 9 that qualify");
        }
    }
    // Where each object stands: 10 that qualify; then with 1 object's
    // second night taken away, 9 and 1 that needs a night; and an object
    // that is no near-Earth asteroid needs more than a night.
    {
        std::vector<Report_position> in = application_positions(10, 3);
        Report_selection chosen = select_positions(in, options);
        Ades_file file = build_ades(chosen.kept, obs, options, true, "");
        std::vector<Application_object> progress;
        check_application(file, chosen.kept, &progress);
        long qualify = 0;
        for (const Application_object &o : progress) {
            qualify += o.qualifies && !o.needs_a_night ? 1 : 0;
        }
        test::check(progress.size() == 10 && qualify == 10 &&
            progress[0].packed == "01000" && progress[9].packed == "01009" &&
            progress[0].positions == std::vector<long>({3, 3}) &&
            progress[0].near_earth && progress[0].numbered &&
            std::fabs(progress[0].predicted_v - 17.2) < 1e-12,
            "10 objects, each standing as it is: 3 and 3, qualifying");
        in.erase(in.begin() + 3, in.begin() + 6);
        for (int i = 6; i < 9; ++i) {
            in[static_cast<std::size_t>(i)].near_earth = false;
        }
        chosen = select_positions(in, options);
        file = build_ades(chosen.kept, obs, options, true, "");
        progress.clear();
        check_application(file, chosen.kept, &progress);
        test::check(progress.size() == 10 && !progress[0].qualifies &&
            progress[0].needs_a_night &&
            progress[0].positions == std::vector<long>({3}),
            "an object with 1 good night needs a second");
        test::check(!progress[1].qualifies && !progress[1].needs_a_night &&
            !progress[1].near_earth,
            "an object that is no near-Earth asteroid needs more than a "
            "night");
        test::check(progress[2].qualifies && !progress[2].needs_a_night,
            "the rest stand as before");
    }
    // 11 objects with 1 at fault still make 10.
    {
        std::vector<Report_position> in = application_positions(11, 3);
        in[4].predicted_v = 15.0;
        const auto got = run(in, true, obs);
        test::check(count(got.second, true, "is predicted at V 15.0") == 1 &&
            count(got.second, true, "objects meet the rules") == 0,
            "11 objects with 1 too bright: that 1 is named, and 10 "
            "suffice");
    }
    // Under 3 on a night cannot get past the selection; judged directly.
    {
        std::vector<Report_position> in = application_positions(10, 3);
        Report_selection chosen = select_positions(in, options);
        const Ades_file file = build_ades(chosen.kept, obs, options, true,
            "");
        chosen.kept.erase(chosen.kept.begin());
        test::check(count(check_application(file, chosen.kept), true,
            "1000 has 2 positions on a night") == 1,
            "2 positions on a night is an error");
    }
    {
        Report_options all = options;
        all.most_per_night = 0;
        const Report_selection chosen =
            select_positions(application_positions(10, 7), all);
        const Ades_file file = build_ades(chosen.kept, obs, all, true, "");
        const std::vector<Ades_finding> got =
            check_application(file, chosen.kept);
        test::check(errors_in(got) == 0 && count(got, false,
            "has 7 positions on a night") == 20,
            "more than 5 on a night draws a warning for each");
    }
    {
        std::vector<Report_position> in = application_positions(10, 3);
        for (std::size_t i = 0; i < in.size(); ++i) {
            if (in[i].night == 0 && (i / 3) % 2 == 1) {
                in[i].when = add_seconds(in[i].when, 20.0 * 86400.0);
            }
        }
        const auto got = run(in, true, obs);
        test::check(errors_in(got.second) == 0 && count(got.second, false,
            "days apart") == 10,
            "nights 3 weeks apart draw a warning, not an error");
    }
    {
        const auto plain = run(application_positions(10, 3), false, obs);
        test::check(count(plain.second, true, "no comment line") == 1,
            "a report built as an ordinary one lacks the comment line");
        Observatory coded = obs;
        coded.report.mpc_code = "Z99";
        const auto got = run(application_positions(10, 3), true, coded);
        test::check(count(got.second, true, "carries the code XXX, not "
            "'Z99'") == 1, "an application under an assigned code is "
            "refused");
    }
}

}  // namespace

// Runs the report tests. The 1 argument is the path of ades_values.json;
// OBJ_TEST_ADES_XSD, when set, names the MPC's schema.
int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::cerr << "usage: report_test <ades_values.json>\n";
        return 2;
    }
    const Ades_values values = load_ades_values(argv[1]);
    test_from_table();
    test_select();
    test_comment();
    test_build(values);
    test_application(values);
    return test::test_result();
}
