// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/wbpp_log_test.cpp
// Purpose:       Tests for the WBPP log reader on logs written for the
//                purpose, shaped like PixInsight's: master lines, the target
//                list, flat groups to skip, repeated runs, and the search
//                for logs under a work folder.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include "fits_fixture.hpp"
#include "test_util.hpp"
#include "wbpp_log.hpp"

namespace {

using namespace objectica;

// Writes the text to a file, replacing what was there.
void
write_text(const std::string &path, const std::string &text)
{
    std::ofstream out(path);
    out << text;
}

// A log in WBPP's shape. Each line carries the time stamp, as real ones do.
std::string
make_log(const std::string &stamp, const std::string &dark,
    const std::string &flat, const std::string &bias,
    const std::vector<std::string> &lights)
{
    const std::string t = "[" + stamp + "] ";
    std::string s;
    s += t + "* Begin calibration of Flat frames\n";
    s += t + "* Master dark: /masters/flatdark.xisf\n";
    s += t + "* Calibration of 2 target frames.\n";
    s += t + "[000] /flats/a.fits\n";
    s += t + "[001] /flats/b.fits\n";
    s += t + "* End calibration of Flat frames\n";
    s += t + "* Begin calibration of Light frames\n";
    s += t + "Group of " + std::to_string(lights.size()) +
        " Light frames\n";
    s += t + "Master Dark automatic match\n";
    s += t + "Master bias: " + bias + "\n";
    s += t + "* Master dark: " + dark + "\n";
    s += t + "* Master flat: " + flat + "\n";
    s += t + "IC.masterDarkPath = \"/somewhere/else.xisf\";\n";
    s += t + "* Loading master dark frame: " + dark + "\n";
    s += t + "* Calibration of " + std::to_string(lights.size()) +
        " target frames.\n";
    for (std::size_t i = 0; i < lights.size(); ++i) {
        std::string n = std::to_string(i);
        n.insert(0, 3 - std::min<std::size_t>(3, n.size()), '0');
        s += t + "[" + n + "] " + lights[i] + "\n";
    }
    s += t + "[abc] /not/a/frame.fits\n";
    s += t + "Master dark: /too/late.xisf\n";
    s += t + "* End calibration of Light frames\n";
    s += t + "[000] /after/the/block.fits\n";
    return s;
}

}  // namespace

// Runs the WBPP log reader's tests on logs written under a temporary folder:
// 1 log, a missing and an empty log, several runs, and the search for logs.
int
main()
{
    namespace fs = std::filesystem;
    const std::string root = test::temp_path("wbpp");
    fs::remove_all(root);
    fs::create_directories(root + "/M1/run1/logs");
    fs::create_directories(root + "/M1/run2/logs/deeper");
    fs::create_directories(root + "/M1/run2/calibrated");

    const std::string log1 = root + "/M1/run1/logs/20260101.log";
    write_text(log1, make_log("2026-01-01 10:00:00", "/m/dark_a.xisf",
        "/m/flat_a.xisf", "none", {"/l/one.fits", "/l/two.fits"}));

    // ---- one log ----
    const std::vector<Wbpp_group> groups = parse_wbpp_log(log1);
    test::check_eq(groups.size(), std::size_t(1),
        "the flat group is skipped; 1 light group");
    if (groups.size() == 1) {
        const Wbpp_group &g = groups[0];
        test::check_eq(g.master_dark, std::string("/m/dark_a.xisf"), "dark");
        test::check_eq(g.master_flat, std::string("/m/flat_a.xisf"), "flat");
        test::check_eq(g.master_bias, std::string(""),
            "'none' reads as no bias");
        test::check_eq(g.run_time, std::string("2026-01-01 10:00:00"),
            "run time from the stamp");
        test::check_eq(g.lights.size(), std::size_t(2),
            "2 lights; the malformed entry and the one after the block "
            "are not counted");
        test::check(g.lights.size() == 2 && g.lights[1] == "/l/two.fits",
            "light path");
    }

    bool threw = false;
    try {
        parse_wbpp_log(root + "/missing.log");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a missing log throws");
    write_text(root + "/M1/run1/logs/empty.log", "");
    test::check(parse_wbpp_log(root + "/M1/run1/logs/empty.log").empty(),
        "an empty log has no groups");

    // ---- several runs: the latest wins, and a change is remembered ----
    write_text(root + "/M1/run2/logs/20260301.log",
        make_log("2026-03-01 09:00:00", "/m/dark_b.xisf", "/m/flat_a.xisf",
        "/m/bias.xisf", {"/l/two.fits", "/l/three.fits"}));
    // Files that must not be read as logs.
    write_text(root + "/M1/run2/logs/deeper/nested.log",
        make_log("2027-01-01 00:00:00", "/m/x.xisf", "/m/x.xisf", "none",
        {"/l/one.fits"}));
    write_text(root + "/M1/run2/calibrated/notalog.log",
        make_log("2027-01-01 00:00:00", "/m/x.xisf", "/m/x.xisf", "none",
        {"/l/one.fits"}));
    write_text(root + "/M1/run2/logs/container.xpsm", "<xml/>");

    Wbpp_index index;
    std::vector<std::string> unreadable;
    const int logs = index.add_directory(root, unreadable);
    test::check_eq(logs, 3, "3 logs: only .log files directly in a logs "
        "folder");
    test::check(unreadable.empty(), "all readable");
    test::check_eq(index.light_count(), std::size_t(3), "3 distinct lights");

    const auto one = index.find("/l/one.fits");
    test::check(one && one->master_dark == "/m/dark_a.xisf" &&
        one->runs == 1 && !one->earlier_runs_differ,
        "a frame in one run takes that run's masters");
    const auto two = index.find("/l/two.fits");
    test::check(two && two->master_dark == "/m/dark_b.xisf" &&
        two->master_bias == "/m/bias.xisf" &&
        two->run_time == "2026-03-01 09:00:00",
        "a frame in 2 runs takes the later run's masters");
    test::check(two && two->runs == 2 && two->earlier_runs_differ,
        "and records that the runs disagreed");
    test::check(!index.find("/l/unknown.fits").has_value(),
        "an unlisted frame is not found");
    test::check(!index.find("/flats/a.fits").has_value(),
        "flat frames are not indexed as lights");

    // Order of reading must not decide the winner: add the older run last.
    Wbpp_index reversed;
    for (const Wbpp_group &g :
        parse_wbpp_log(root + "/M1/run2/logs/20260301.log")) {
        reversed.add_group(g);
    }
    for (const Wbpp_group &g : parse_wbpp_log(log1)) {
        reversed.add_group(g);
    }
    const auto two_r = reversed.find("/l/two.fits");
    test::check(two_r && two_r->master_dark == "/m/dark_b.xisf" &&
        two_r->earlier_runs_differ,
        "the later run wins whichever log is read first");

    threw = false;
    try {
        Wbpp_index bad;
        bad.add_directory(root + "/no/such/dir", unreadable);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a missing folder throws");

    fs::remove_all(root);
    return test::test_result();
}
