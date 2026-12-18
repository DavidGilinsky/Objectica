// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/observatory_test.cpp
// Purpose:       Tests for the observatory file: parsing and its errors, rig
//                matching, the 2 time rules with delay, the suspect-timing
//                checks, and site resolution. All places are invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.3.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "observatory.hpp"
#include "test_util.hpp"

namespace {

using namespace objectica;

const char *k_obs = R"({
  "sites": [
    {"name": "Ridge", "latitude_deg": 31.5, "longitude_deg": -111.25,
     "elevation_m": 700.0},
    {"name": "Desert", "latitude_deg": 33.0, "longitude_deg": -113.0,
     "elevation_m": 300.0, "match_tolerance_deg": 0.01}
  ],
  "rigs": [
    {"name": "Big", "site": "Ridge",
     "match": {"width": 9576, "height": 6388,
               "focal_min_mm": 1250, "focal_max_mm": 1340},
     "time": {"source": "start_plus_half", "delay_s": 0.25,
              "clock": "gps_pps", "usual_midpoint_gap_s": 0.55,
              "midpoint_gap_tolerance_s": 0.2}},
    {"name": "Mid", "site": "Ridge",
     "match": {"instrument_any": ["ASI4400", "ASI2600"]},
     "time": {"source": "program_midpoint"}},
    {"name": "Empty"},
    {"name": "Travel", "match": {"telescope_any": ["Travel"]}}
  ]
})";

// The header facts of an invented frame from the rig "Big": camera, 1295 mm
// focal length, a 300 s exposure with DATE-AVG 0.55 s past its middle, and a
// position at the site "Ridge".
Frame_meta
big_frame()
{
    Frame_meta m;
    m.instrument = "ZWO ASI6200MC Pro";
    m.focal_length_mm = 1295.0;
    m.exposure_s = 300.0;
    m.date_obs = parse_utc("2026-01-10T03:00:00.000000");
    m.date_avg = parse_utc("2026-01-10T03:02:30.550000");
    m.site_lat_deg = 31.5001;
    m.site_long_deg = -111.2502;
    m.site_elev_m = 702.0;
    return m;
}

// True when parse_observatory refuses the text with a std::runtime_error
// whose message contains expect_in_message.
bool
throws(const std::string &json, const std::string &expect_in_message)
{
    try {
        parse_observatory(json);
    } catch (const std::runtime_error &e) {
        return std::string(e.what()).find(expect_in_message) !=
            std::string::npos;
    }
    return false;
}

// True when any of the lines contains `part`.
bool
mentions(const std::vector<std::string> &lines, const std::string &part)
{
    for (const std::string &l : lines) {
        if (l.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

// Runs the observatory file tests: parsing and its errors, rig matching, the
// time rules, the site, and the mpc, report, data and catalog sections. With
// OBJ_TEST_OBSERVATORY naming the shipped example, that file is checked too.
int
main()
{
    const Observatory obs = parse_observatory(k_obs);
    test::check_eq(obs.sites.size(), std::size_t(2), "2 sites");
    test::check_eq(obs.rigs.size(), std::size_t(4), "4 rigs");
    test::check(obs.rigs[0].time.clock == Clock_kind::GpsPps, "clock kind");
    test::check_eq(std::string(clock_kind_name(Clock_kind::GpsPps)),
        std::string("gps_pps"), "clock name");
    test::check(obs.rigs[1].time.source == Time_source::ProgramMidpoint,
        "time source");
    test::check(!obs.rigs[1].time.usual_midpoint_gap_s.has_value(),
        "an unset usual gap stays unset");

    // ---- errors say what is wrong ----
    test::check(throws("nonsense", "observatory"), "not JSON");
    test::check(throws(R"({"sites": [{"name": "A"}]})", "observatory"),
        "site without coordinates");
    test::check(throws(R"({"sites": [{"name": "A", "latitude_deg": 95,
        "longitude_deg": 0, "elevation_m": 0}]})", "latitude"),
        "latitude out of range");
    test::check(throws(R"({"sites": [
        {"name": "A", "latitude_deg": 1, "longitude_deg": 1, "elevation_m": 1},
        {"name": "A", "latitude_deg": 2, "longitude_deg": 2, "elevation_m": 2}
        ]})", "twice"), "duplicate site");
    test::check(throws(R"({"rigs": [{"name": "R", "site": "Nowhere"}]})",
        "Nowhere"), "rig naming an undefined site");
    test::check(throws(R"({"rigs": [{"name": "R",
        "time": {"source": "guess"}}]})", "guess"), "bad time source");
    test::check(throws(R"({"rigs": [{"name": "R",
        "time": {"clock": "sundial"}}]})", "sundial"), "bad clock");
    test::check(throws(R"({"rigs": [{"name": "R",
        "time": {"midpoint_gap_tolerance_s": -1}}]})", "negative"),
        "negative tolerance");
    test::check(parse_observatory("{}").rigs.empty(),
        "an empty file is valid and has no rigs");

    // ---- rig matching ----
    Frame_meta big = big_frame();
    const Rig *rig = match_rig(obs, big, 9576, 6388);
    test::check(rig != nullptr && rig->name == "Big", "matches by size and "
        "focal length");
    test::check(match_rig(obs, big, 9576, 6000) == nullptr,
        "wrong height does not match");
    big.focal_length_mm = 900.0;
    test::check(match_rig(obs, big, 9576, 6388) == nullptr,
        "focal length out of range does not match");
    big.focal_length_mm.reset();
    test::check(match_rig(obs, big, 9576, 6388) == nullptr,
        "a missing focal length fails a focal length condition");

    Frame_meta mid;
    mid.instrument = "ZWO ASI4400MC Pro";
    const Rig *mid_rig = match_rig(obs, mid, 8192, 5460);
    test::check(mid_rig != nullptr && mid_rig->name == "Mid",
        "matches by instrument substring");
    Frame_meta nothing;
    test::check(match_rig(obs, nothing, 100, 100) == nullptr,
        "a rig with no conditions claims nothing");

    // ---- timing: start plus half, with delay ----
    big = big_frame();
    rig = match_rig(obs, big, 9576, 6388);
    Frame_timing t = resolve_timing(big, rig);
    test::check(t.mid_exposure.has_value(), "time resolved");
    test::check_eq(format_utc(*t.mid_exposure, 6),
        std::string("2026-01-10T03:02:30.250000"),
        "start + 150 s + 0.25 s delay");
    test::check(t.midpoint_gap_s && *t.midpoint_gap_s > 0.5499 &&
        *t.midpoint_gap_s < 0.5501, "gap is 0.55 s");
    test::check(!t.suspect, "usual gap: not suspect");
    test::check(t.rule.find("delay") != std::string::npos,
        "the rule text records the delay");

    // The gap check, either side of the tolerance.
    big.date_avg = parse_utc("2026-01-10T03:02:30.740000");    // gap 0.74
    test::check(!resolve_timing(big, rig).suspect,
        "0.19 s from usual is inside the 0.2 s tolerance");
    big.date_avg = parse_utc("2026-01-10T03:02:30.760000");    // gap 0.76
    t = resolve_timing(big, rig);
    test::check(t.suspect && mentions(t.reasons, "2 midpoints differ"),
        "0.21 s from usual is suspect, with the reason");
    // An interrupted exposure: the program's midpoint is far too early.
    big.date_avg = parse_utc("2026-01-10T03:02:18.271000");
    test::check(resolve_timing(big, rig).suspect,
        "a gap of -11.7 s is suspect");
    // No DATE-AVG: the check cannot be made and nothing is flagged.
    big.date_avg.reset();
    t = resolve_timing(big, rig);
    test::check(!t.suspect && !t.midpoint_gap_s.has_value(),
        "without DATE-AVG there is no gap and no flag");

    // Missing inputs.
    big.exposure_s = 0.0;
    t = resolve_timing(big, rig);
    test::check(t.suspect && !t.mid_exposure.has_value(),
        "a zero exposure gives no time and is suspect");

    // ---- timing: program midpoint ----
    mid.date_obs = parse_utc("2026-10-04T08:36:57.336498");
    mid.exposure_s = 60.0;
    t = resolve_timing(mid, mid_rig);
    test::check(t.suspect && !t.mid_exposure.has_value() &&
        mentions(t.reasons, "DATE-AVG"),
        "the rule needs DATE-AVG; without it there is no time, and no "
        "silent fallback to the other rule");
    mid.date_avg = parse_utc("2026-10-04T08:37:27.900000");
    t = resolve_timing(mid, mid_rig);
    test::check(!t.suspect && t.mid_exposure &&
        format_utc(*t.mid_exposure, 3) == "2026-10-04T08:37:27.900",
        "with DATE-AVG the rule uses it");

    // ---- timing: no rig ----
    t = resolve_timing(big_frame(), nullptr);
    test::check(t.mid_exposure.has_value() && t.suspect &&
        mentions(t.reasons, "no rig matched"),
        "without a rig the default is used and the frame is suspect");

    // ---- site ----
    big = big_frame();
    Site_result s = resolve_site(big, obs, rig);
    test::check(s.site != nullptr && s.site->name == "Ridge" &&
        s.warnings.empty(), "header agrees with the rig's site");

    big.site_elev_m = 725.0;
    s = resolve_site(big, obs, rig);
    test::check(s.site != nullptr && mentions(s.warnings, "elevation"),
        "an elevation 25 m off is reported; the site still resolves");

    big.site_lat_deg = 33.0;
    big.site_long_deg = -113.0;
    s = resolve_site(big, obs, rig);
    test::check(s.site == nullptr && mentions(s.warnings, "Desert"),
        "a rig found at another site leaves the site unknown and says "
        "where it is");

    big.site_lat_deg = 40.0;
    s = resolve_site(big, obs, rig);
    test::check(s.site == nullptr && mentions(s.warnings, "not at"),
        "a position at no configured site is reported");

    big.site_lat_deg.reset();
    big.site_long_deg.reset();
    s = resolve_site(big, obs, rig);
    test::check(s.site != nullptr && mentions(s.notes, "on trust"),
        "no header position: the rig's site, taken on trust and noted");

    Frame_meta travel;
    travel.telescope = "Travel Scope 80";
    const Rig *travel_rig = match_rig(obs, travel, 10, 10);
    test::check(travel_rig != nullptr && travel_rig->name == "Travel",
        "matches by telescope substring");
    s = resolve_site(travel, obs, travel_rig);
    test::check(s.site == nullptr && !s.warnings.empty(),
        "a travelling rig with no header position has no site");
    travel.site_lat_deg = 33.005;
    travel.site_long_deg = -113.005;
    s = resolve_site(travel, obs, travel_rig);
    test::check(s.site != nullptr && s.site->name == "Desert",
        "a travelling rig takes its site from the header position");
    travel.site_lat_deg = 33.02;    // outside Desert's 0.01 degree tolerance
    s = resolve_site(travel, obs, travel_rig);
    test::check(s.site == nullptr, "each site's own tolerance applies");
    s = resolve_site(travel, obs, nullptr);
    test::check(s.site == nullptr, "no rig and no matching site: unknown");

    // ---- the shipped example must load ----
    const char *path = std::getenv("OBJ_TEST_OBSERVATORY");
    if (path != nullptr) {
        const Observatory example = load_observatory(path);
        test::check(example.sites.size() == 1 && example.rigs.size() == 2,
            "example file loads with 1 site and 2 rigs");
        test::check(!example.catalog.online,
            "the example leaves catalog services turned off");
        test::check(example.catalog.fetch_faintest.value_or(0.0) == 19.0 &&
            example.catalog.cache_dir.empty(),
            "the example's catalog section is read");
        test::check(example.data.jpl_contact.empty() &&
            example.data.dir.empty() && example.data.sources.empty(),
            "the example enters no contact address and no data folder");
        test::check(!example.mpc.online && example.mpc.contact.empty(),
            "the example leaves the MPC's API turned off and enters no "
            "contact address");
        test::check(example.report.mpc_code.empty() &&
            example.report.submitter == "E. X. Ample" &&
            example.report.measurers.size() == 1 &&
            example.report.position_source == "GPS",
            "the example's report section: an invented name and no code");
        test::check(example.rigs[0].telescope.design == "Refractor" &&
            example.rigs[0].telescope.mode == "CMO" &&
            example.rigs[0].telescope.aperture_m.value_or(0.0) == 0.15 &&
            example.rigs[1].telescope.design.empty() &&
            !example.rigs[1].telescope.aperture_m,
            "the example's first rig describes its telescope; the second "
            "does not");
    }
    // The MPC's API: off unless turned on.
    test::check(!parse_observatory("{}").mpc.online &&
        !parse_observatory("{\"mpc\": {}}").mpc.online,
        "the MPC's API is off unless turned on");
    const Observatory with_mpc = parse_observatory("{\"mpc\": {\"online\": "
        "true, \"url\": \"http://127.0.0.1:1/api\", "
        "\"orbit_max_age_days\": 7}}");
    test::check(with_mpc.mpc.contact.empty() &&
        with_mpc.mpc.submit_test_root.empty() &&
        parse_observatory("{\"mpc\": {\"contact\": \"someone@example.org\","
        " \"submit_test_root\": \"http://127.0.0.1:1\"}}").mpc.contact ==
        "someone@example.org", "the contact address is empty unless "
        "entered");
    test::check(with_mpc.mpc.online &&
        with_mpc.mpc.url == "http://127.0.0.1:1/api" &&
        with_mpc.mpc.orbit_max_age_days.value_or(0.0) == 7.0,
        "the mpc section is read");
    bool bad_age = false;
    try {
        parse_observatory("{\"mpc\": {\"orbit_max_age_days\": -1}}");
    } catch (const std::runtime_error &) {
        bad_age = true;
    }
    test::check(bad_age, "a negative age is refused");
    // N.I.N.A.'s section: nothing assumed when absent.
    const Observatory no_nina = parse_observatory("{}");
    test::check(no_nina.nina.template_path.empty() &&
        no_nina.nina.sequence_folder.empty() &&
        no_nina.nina.time_zone.empty() &&
        !no_nina.nina.preparation_minutes, "no nina section, nothing set");
    const Observatory with_nina = parse_observatory("{\"nina\": "
        "{\"template\": \"/t/x.json\", \"sequence_folder\": \"/t/seq\", "
        "\"time_zone\": \"Europe/Berlin\", \"preparation_minutes\": 12}}");
    test::check(with_nina.nina.template_path == "/t/x.json" &&
        with_nina.nina.sequence_folder == "/t/seq" &&
        with_nina.nina.time_zone == "Europe/Berlin" &&
        with_nina.nina.preparation_minutes.value_or(0.0) == 12.0,
        "the nina section is read");
    bool bad_preparation = false;
    try {
        parse_observatory("{\"nina\": {\"preparation_minutes\": -1}}");
    } catch (const std::runtime_error &) {
        bad_preparation = true;
    }
    test::check(bad_preparation, "a negative preparation time is refused");
    // The report section and a rig's telescope. Nothing is assumed when
    // they are absent.
    const Observatory no_report = parse_observatory(
        "{\"rigs\": [{\"name\": \"R\"}]}");
    test::check(no_report.report.mpc_code.empty() &&
        no_report.report.submitter.empty() &&
        no_report.report.observers.empty() &&
        no_report.report.measurers.empty() &&
        no_report.report.position_source.empty() &&
        no_report.rigs[0].telescope.design.empty() &&
        no_report.rigs[0].telescope.mode.empty() &&
        !no_report.rigs[0].telescope.aperture_m,
        "with no report section and no telescope nothing is set");
    const Observatory with_report = parse_observatory(
        "{\"report\": {\"mpc_code\": \"Z99\", \"observatory_name\": "
        "\"Example Ridge\", \"submitter\": \"E. X. Ample\", "
        "\"institution\": \"A Society\", \"observers\": [\"A. One\", "
        "\"B. Two\"], \"measurers\": [\"C. Three\"], "
        "\"position_source\": \"a survey\"}, \"rigs\": [{\"name\": "
        "\"R\", \"telescope\": {\"name\": \"T\", \"design\": "
        "\"Reflector\", \"aperture_m\": 0.25, \"f_ratio\": 4.5, "
        "\"detector\": \"CCD\", \"mode\": \"CCD\"}}]}");
    test::check(with_report.report.mpc_code == "Z99" &&
        with_report.report.observatory_name == "Example Ridge" &&
        with_report.report.submitter == "E. X. Ample" &&
        with_report.report.institution == "A Society" &&
        with_report.report.observers.size() == 2 &&
        with_report.report.observers[1] == "B. Two" &&
        with_report.report.measurers.size() == 1 &&
        with_report.report.position_source == "a survey",
        "the report section is read");
    const Telescope_facts &scope = with_report.rigs[0].telescope;
    test::check(scope.name == "T" && scope.design == "Reflector" &&
        scope.detector == "CCD" && scope.mode == "CCD" &&
        scope.aperture_m.value_or(0.0) == 0.25 &&
        scope.f_ratio.value_or(0.0) == 4.5, "a rig's telescope is read");
    bool bad_aperture = false;
    try {
        parse_observatory("{\"rigs\": [{\"name\": \"R\", \"telescope\": "
            "{\"aperture_m\": 0}}]}");
    } catch (const std::runtime_error &) {
        bad_aperture = true;
    }
    test::check(bad_aperture, "an aperture of 0 is refused");
    // The data section: where outside files are kept, the contact address
    // for JPL, and other sources by file name. All empty unless entered.
    const Observatory no_data = parse_observatory("{}");
    test::check(no_data.data.dir.empty() && no_data.data.jpl_contact.empty()
        && no_data.data.sources.empty(),
        "with no data section nothing is set and no contact is sent");
    const Observatory with_data = parse_observatory(
        "{\"data\": {\"dir\": \"/d\", \"jpl_contact\": "
        "\"someone@example.org\", \"sources\": {\"de440.bsp\": "
        "\"file:///m/de440.bsp\"}}}");
    test::check(with_data.data.dir == "/d" &&
        with_data.data.jpl_contact == "someone@example.org" &&
        with_data.data.sources.size() == 1 &&
        with_data.data.sources[0].first == "de440.bsp" &&
        with_data.data.sources[0].second == "file:///m/de440.bsp",
        "the data section is read");
    test::check(!parse_observatory("{}").catalog.online,
        "with no catalog section no service may be asked");
    test::check(parse_observatory(
        "{\"catalog\": {\"online\": true, \"cache_dir\": \"/x\"}}")
        .catalog.online, "online is read when set");
    bool threw = false;
    try {
        load_observatory("/no/such/observatory.json");
    } catch (const std::runtime_error &e) {
        threw = std::string(e.what()).find("/no/such/observatory.json") !=
            std::string::npos;
    }
    test::check(threw, "a missing file throws and names the path");
    return test::test_result();
}
