// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/report_builder_test.cpp
// Purpose:       Tests of building and checking a report in 1 call: when
//                it is valid, when it is only not checked, and what is
//                refused.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// usage: report_builder_test <ades_values.json>
// Every name and position is invented.

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "report_builder.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const char *k_observatory = R"({
  "report": {"submitter": "E. X. Ample", "observers": ["E. X. Ample"],
    "measurers": ["E. X. Ample"], "position_source": "GPS"},
  "sites": [{"name": "Example Ridge", "latitude_deg": 31.5,
    "longitude_deg": -111.25, "elevation_m": 700.4}],
  "rigs": [{"name": "rig-a", "site": "Example Ridge",
    "time": {"random_uncertainty_s": 0.1, "systematic_uncertainty_s": 0.5},
    "telescope": {"design": "Refractor", "aperture_m": 0.15,
      "f_ratio": 8.5, "detector": "CMOS", "mode": "CMO"}}]
})";

// `each` positions, 10 minutes apart on 1 night, of each of `objects`
// numbered near-Earth objects fitted as trails.
std::vector<Report_position>
positions(int objects, int each)
{
    std::vector<Report_position> out;
    for (int o = 0; o < objects; ++o) {
        for (int k = 0; k < each; ++k) {
            Report_position p;
            p.packed = "0" + std::to_string(1001 + o);
            p.frame = "f" + std::to_string(k) + ".sky.fits";
            p.rig = "rig-a";
            p.catalog = "Gaia3E";
            p.band = "Gaia G";
            char utc[40];
            std::snprintf(utc, sizeof utc, "2026-01-02T03:%02d:05.674",
                4 + 10 * k);
            p.when = *parse_utc(utc);
            p.ra_deg = 10.5 + o + 0.001 * k;
            p.dec_deg = 20.0 + o;
            p.sigma_ra_arcsec = 0.137;
            p.sigma_dec_arcsec = 0.212;
            p.mag = 17.4;
            p.sigma_mag = 0.08;
            p.exposure_s = 300.0;
            p.rms_fit_arcsec = 0.04;
            p.stars = 2345;
            p.predicted_v = 17.2;
            p.near_earth = true;
            p.numbered = true;
            p.trail_arcsec = 2.5;
            p.seeing_arcsec = 3.3;
            p.fitted_as_trail = true;
            out.push_back(p);
        }
    }
    return out;
}

}  // namespace

// Builds reports from invented positions and checks the verdicts. The
// argument is the MPC's lists of valid values.
int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: report_builder_test "
            "<ades_values.json>\n");
        return 2;
    }
    const Ades_values values = load_ades_values(argv[1]);
    const Observatory obs = parse_observatory(k_observatory);

    // What counts: each refusal of the schema and each finding that is an
    // error; a warning does not. Valid needs the schema's verdict too.
    {
        Checked_report counted;
        counted.schema_checked = true;
        test::check(counted.errors() == 0 && counted.valid(),
            "count: checked and clean is valid");
        counted.findings.push_back({false, "a warning"});
        test::check(counted.errors() == 0 && counted.valid(),
            "count: a warning is not an error");
        counted.findings.push_back({true, "an error"});
        test::check(counted.errors() == 1 && !counted.valid(),
            "count: a finding that is an error counts");
        counted.schema_errors = {"line 3: refused", "line 9: refused"};
        test::check_eq(counted.errors(), 3L,
            "count: each refusal of the schema counts");
        counted.findings.clear();
        test::check(counted.errors() == 2 && !counted.valid(),
            "count: the schema's refusals alone make it not valid");
    }

    // No schema to check against: no error, and yet not valid.
    Checked_report report = make_report(positions(2, 4), obs,
        Report_options(), false, values, "", "Objectica test");
    test::check_eq(report.chosen.kept.size(), std::size_t(8),
        "ordinary: every position of 2 objects kept");
    test::check(!report.schema_checked && report.schema_errors.empty(),
        "ordinary: the schema was not checked");
    test::check_eq(report.errors(), 0L, "ordinary: no error");
    test::check(!report.valid(),
        "ordinary: not valid without the schema's verdict");
    test::check(report.xml.find("<ades") != std::string::npos &&
        report.psv.find("permID") != std::string::npos,
        "ordinary: both forms are written");
    test::check(report.xml.find("Objectica test") != std::string::npos,
        "ordinary: the software named is in the report");
    test::check(!report.application && report.progress.empty(),
        "ordinary: no application's progress");

    // A schema that cannot be read stops the build: a report must not
    // pass for checked against a file that was never read.
    bool unread = false;
    try {
        make_report(positions(2, 4), obs, Report_options(), false, values,
            "/no/such/schema.xsd", "Objectica test");
    } catch (const std::runtime_error &) {
        unread = true;
    }
    test::check(unread, "a schema that cannot be read is an error");

    // At most 5 an object a night are kept, and the rest noted.
    report = make_report(positions(1, 8), obs, Report_options(), false,
        values, "", "Objectica test");
    test::check_eq(report.chosen.kept.size(), std::size_t(5),
        "choosing: 5 of 8 positions of a night");
    test::check(!report.chosen.notes.empty(),
        "choosing: what was left out is noted");

    // An application: its rules are added and each object's standing
    // worked out; 2 objects on 1 night do not make one.
    report = make_report(positions(2, 4), obs, Report_options(), true,
        values, "", "Objectica test");
    test::check(report.application, "application: marked as one");
    test::check_eq(report.progress.size(), std::size_t(2),
        "application: 2 objects' standing");
    test::check(report.progress[0].needs_a_night &&
        !report.progress[0].qualifies,
        "application: 1 night is not enough");
    test::check(report.errors() > 0,
        "application: the application's rules count as errors");

    // Nothing to report is refused, as is too thin a night.
    for (int each : {0, 2}) {
        bool threw = false;
        try {
            make_report(positions(1, each), obs, Report_options(), false,
                values, "", "Objectica test");
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "refused: " + std::to_string(each) +
            " positions of an object leave nothing to report");
    }
    // A rig the observatory file does not describe cannot be reported.
    std::vector<Report_position> other = positions(1, 4);
    for (Report_position &p : other) {
        p.rig = "no-such-rig";
    }
    bool threw = false;
    try {
        make_report(other, obs, Report_options(), false, values, "",
            "Objectica test");
    } catch (const std::exception &) {
        threw = true;
    }
    test::check(threw, "refused: a rig the observatory file lacks");
    return test::test_result();
}
