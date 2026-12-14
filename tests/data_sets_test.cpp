// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          data_sets_test.cpp
// Purpose:       Tests of data_sets.cpp with no network: invented files
//                stand for the servers' and are fetched through file://
//                addresses. Covers the registry, where the data folder is,
//                the content check of each kind of file, fetching (first
//                time, again, continued, a replaced file, a bad file), the
//                record and the digest check, who is sent a contact
//                address, and the leap second table from fetched files.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "data_sets.hpp"
#include "sha256.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// Writes the bytes to the file, replacing what it held.
void
write_file(const std::string &path, const std::string &bytes)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << bytes;
}

// The whole file as bytes.
std::string
read_file(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// A stand-in for a JPL file: the 8 opening characters and invented bytes.
std::string
spk_bytes(int length, int seed)
{
    std::string bytes = "DAF/SPK ";
    for (int i = 8; i < length; ++i) {
        bytes.push_back(static_cast<char>((i * 13 + seed) % 251));
    }
    return bytes;
}

// 3 rows in the layout of tai-utc.dat, the last 2 leap seconds and the
// first.
const char *k_tai_utc =
    " 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.0       S + (MJD - 41317.) X"
    " 0.0      S\n"
    " 2015 JUL  1 =JD 2457204.5  TAI-UTC=  36.0       S + (MJD - 41317.) X"
    " 0.0      S\n"
    " 2017 JAN  1 =JD 2457754.5  TAI-UTC=  37.0       S + (MJD - 41317.) X"
    " 0.0      S\n";

// The opening of an IERS Bulletin C with that statement about a leap second in
// it.
std::string
bulletin(const std::string &statement)
{
    return "                          INFORMATION ON UTC - TAI\n\n " +
        statement + "\n The difference between Coordinated Universal Time "
        "UTC and the\n International Atomic Time TAI is :\n";
}

// Days of an Earth orientation file in the IERS layout, invented.
std::string
finals_text(int days, double first_ut1)
{
    std::string text;
    for (int i = 0; i < days; ++i) {
        char line[128];
        std::snprintf(line, sizeof line,
            "%6d %8.2f %c %9.6f%9.6f %9.6f%9.6f  %c%10.7f%10.7f\n",
            261201 + i, 61375.0 + i, i < days - 1 ? 'I' : 'P', 0.1, 0.00003,
            0.3, 0.00004, i < days - 1 ? 'I' : 'P', first_ut1 - 0.001 * i,
            0.00001);
        text += line;
    }
    return text;
}

const char *k_orbits =
    "An invented orbit file in the layout of MPCORB.DAT.\n"
    "--------------------------------------------------------------------"
    "--------------------------------------------------------------------"
    "------------------------\n"
    "00007    5.51  0.15 K2669  12.34567  145.25000  259.50000    5.52000"
    "  0.2301234  0.26751234   2.3861234  0 E2026-AB1  7000  80 1990-2026"
    " 0.55 M-v 3Ek Objectica  0000 (7) Invented                20261101\n";

// The registry holds 6 sets, among them JPL's 2 files that never change, the
// orbit file that does, and the Earth, leap and report schema sets. Every
// address is https and no 2 files share a name.
void
test_registry()
{
    test::check_eq(data_sets().size(), std::size_t(6), "6 data sets");
    const Data_set *jpl = find_data_set("jpl");
    test::check(jpl != nullptr && jpl->files.size() == 2 && !jpl->changes,
        "JPL's 2 files, which never change");
    test::check(find_data_set("orbits") != nullptr &&
        find_data_set("orbits")->changes, "the orbit file changes");
    test::check(find_data_set("earth") != nullptr &&
        find_data_set("leap") != nullptr && find_data_set("leap")->
        files.size() == 2, "the Earth and leap sets");
    test::check(find_data_set("ades") != nullptr &&
        find_data_set("ades")->files.size() == 1 &&
        find_data_set("ades")->files[0].name == "submit.xsd",
        "the report schema's set");
    test::check(find_data_set("weather") == nullptr, "no such set");
    // Every address is https, and no 2 files share a name.
    for (const Data_set &a : data_sets()) {
        for (const Data_file &f : a.files) {
            test::check(f.url.rfind("https://", 0) == 0,
                f.name + " comes over https");
            int same = 0;
            for (const Data_set &b : data_sets()) {
                for (const Data_file &g : b.files) {
                    same += g.name == f.name ? 1 : 0;
                }
            }
            test::check_eq(same, 1, f.name + " is named once");
        }
    }
}

// find_data_dir takes the option first, then OBJECTICA_DATA, the observatory
// file's setting, the XDG data folder and the home folder. Changes those
// environment variables.
void
test_data_dir()
{
    setenv("OBJECTICA_DATA", "/from/env", 1);
    test::check_eq(find_data_dir("/from/option", "/from/settings"),
        std::string("/from/option"), "the option comes first");
    test::check_eq(find_data_dir("", "/from/settings"),
        std::string("/from/env"), "then the environment");
    unsetenv("OBJECTICA_DATA");
    test::check_eq(find_data_dir("", "/from/settings"),
        std::string("/from/settings"), "then the observatory file");
    setenv("XDG_DATA_HOME", "/xdg", 1);
    test::check_eq(find_data_dir("", ""), std::string("/xdg/objectica"),
        "then the XDG data folder");
    unsetenv("XDG_DATA_HOME");
    setenv("HOME", "/home/someone", 1);
    test::check_eq(find_data_dir("", ""),
        std::string("/home/someone/.local/share/objectica"),
        "then the home folder");
}

// The contact address goes to addresses on jpl.nasa.gov and to no other,
// look-alikes included, and to none when none was entered. Only the JPL set's
// files are on JPL's servers, and a source given by file name replaces that
// file's address alone.
void
test_contact()
{
    Fetch_options options;
    options.jpl_contact = "someone@example.org";
    test::check_eq(contact_note_for(
        "https://ssd.jpl.nasa.gov/ftp/eph/planets/bsp/de440.bsp", options),
        std::string("someone@example.org"), "JPL is given the contact");
    test::check_eq(contact_note_for("https://jpl.nasa.gov/x", options),
        std::string("someone@example.org"), "the bare domain too");
    for (const char *other : {
        "https://minorplanetcenter.net/iau/MPCORB/MPCORB.DAT.gz",
        "https://maia.usno.navy.mil/ser7/tai-utc.dat",
        "https://datacenter.iers.org/data/latestVersion/bulletinC.txt",
        "https://notjpl.nasa.gov/x", "https://jpl.nasa.gov.example.org/x",
        "https://example.org/ssd.jpl.nasa.gov/x", "file:///tmp/de440.bsp"}) {
        test::check_eq(contact_note_for(other, options), std::string(),
            std::string(other) + " is not given it");
    }
    options.jpl_contact.clear();
    test::check_eq(contact_note_for("https://ssd.jpl.nasa.gov/x", options),
        std::string(), "none entered, none sent");
    // Every file of the JPL set, and of no other, is on JPL's servers.
    options.jpl_contact = "c";
    for (const Data_set &set : data_sets()) {
        for (const Data_file &f : set.files) {
            test::check_eq(!contact_note_for(f.url, options).empty(),
                set.id == "jpl", f.name + ": contact only if JPL's");
        }
    }
    // Another address for a file replaces the built-in one.
    options.sources.emplace_back("de440.bsp", "file:///mirror/de440.bsp");
    const Data_set *jpl = find_data_set("jpl");
    test::check_eq(url_of(jpl->files[0], options),
        std::string("file:///mirror/de440.bsp"), "a source by file name");
    test::check_eq(url_of(jpl->files[1], options), jpl->files[1].url,
        "the others keep theirs");
}

// parse_bulletin_c reads whether a leap second comes, at the end of which
// month, and how far that vouches (6 months past the month named). A text with
// no usable statement is refused.
void
test_bulletin()
{
    const Bulletin_c none = parse_bulletin_c(bulletin(
        "NO leap second will be introduced at the end of December 2026."));
    test::check(!none.leap_second && none.year == 2026 && none.month == 12,
        "no leap second at the end of December 2026");
    test::check(none.covers_until == *parse_utc("2027-07-01T00:00:00"),
        "which covers through June 2027");
    const Bulletin_c june = parse_bulletin_c(bulletin(
        "NO leap second will be introduced at the end of June 2027."));
    test::check(june.covers_until == *parse_utc("2028-01-01T00:00:00"),
        "a June statement covers through December");
    const Bulletin_c leap = parse_bulletin_c(bulletin(
        "A positive leap second will be introduced at the end of June "
        "2015."));
    test::check(leap.leap_second && leap.year == 2015 && leap.month == 6,
        "a leap second announced");
    for (const std::string &bad : {
        std::string("Nothing about seconds here."),
        bulletin("NO leap second will be introduced at the end of March "
        "2027."),
        bulletin("NO leap second will be introduced at the end of June "
        "soon.")}) {
        bool threw = false;
        try {
            parse_bulletin_c(bad);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a bulletin with no usable statement is refused");
    }
}

// describe_content recognizes each kind of file by its content (written to a
// scratch file in dir) and says what it holds, and refuses a file of the wrong
// kind, a schema or list lacking a part, and a web page under every name.
void
test_content(const std::string &dir)
{
    const std::string path = dir + "/content.bin";
    write_file(path, spk_bytes(4000, 1));
    test::check(describe_content("de440.bsp", path).find("DAF/SPK") !=
        std::string::npos, "a JPL file by its opening bytes");
    // Another kind of JPL binary file, which opens with DAF/CK.
    write_file(path, "DAF/CK  " + spk_bytes(4000, 1).substr(8));
    bool other_kind = false;
    try {
        describe_content("de440.bsp", path);
    } catch (const std::runtime_error &) {
        other_kind = true;
    }
    test::check(other_kind, "a JPL file of another kind is refused");
    write_file(path, k_orbits);
    test::check_eq(describe_content("MPCORB.DAT.gz", path),
        std::string("1 orbits, 0 lines not understood"), "the orbit file");
    write_file(path, finals_text(5, -0.1));
    test::check_eq(describe_content("finals2000A.daily", path),
        std::string("5 days, MJD 61375 to 61379, measured through MJD "
        "61378"), "the Earth orientation file");
    write_file(path, k_tai_utc);
    test::check_eq(describe_content("tai-utc.dat", path),
        std::string("3 values since 1972, the last TAI - UTC = 37 s from "
        "2017-01-01"), "the leap second table");
    write_file(path, bulletin(
        "NO leap second will be introduced at the end of December 2026."));
    test::check_eq(describe_content("bulletinC.txt", path),
        std::string("no leap second at the end of December 2026; leap "
        "seconds known until 2027-07-01"), "the bulletin");
    // The report schema: a schema that names the ades element and the
    // version it takes. A stand-in with both, then 2 with 1 missing.
    const std::string version_type = "<xsd:simpleType name=\"VersionType\">"
        "<xsd:restriction base=\"xsd:string\"><xsd:enumeration "
        "value=\"2022\"/></xsd:restriction></xsd:simpleType>";
    const std::string root_element =
        "<xsd:element name=\"ades\" type=\"ADESType\"/>";
    const std::string open_schema =
        "<xsd:schema xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\">";
    write_file(path, open_schema + version_type + root_element +
        "</xsd:schema>\n");
    test::check_eq(describe_content("submit.xsd", path),
        std::string("the ADES submission schema, version 2022"),
        "the report schema and its version");
    for (const std::string &lacking : {open_schema + root_element +
        "</xsd:schema>\n", open_schema + version_type + "</xsd:schema>\n"}) {
        write_file(path, lacking);
        bool threw = false;
        try {
            describe_content("submit.xsd", path);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, "a schema lacking the version or the ades "
            "element is refused");
    }
    // The MPC's lists as its API answers them.
    write_file(path, "{\"request\": {\"band\": \"all\"}, \"response\": ["
        "{\"allowed\": true, \"band\": \"G\", \"deprecated\": false}, "
        "{\"allowed\": true, \"band\": \"C\", \"deprecated\": true}]}");
    test::check_eq(describe_content("mag-band.json", path),
        std::string("2 bands"), "the list of bands");
    write_file(path, "{\"response\": [{\"ades_code\": \"Gaia3\", "
        "\"deprecated\": false}]}");
    test::check_eq(describe_content("catalog-codes.json", path),
        std::string("1 catalogs"), "the list of catalogs");
    {
        std::string codes = "{";
        for (int k = 0; k < 120; ++k) {
            char code[8];
            std::snprintf(code, sizeof code, "Z%02d", k % 100);
            const std::string c = k < 100 ? code : "Y" +
                std::string(code).substr(1);
            codes += std::string(k > 0 ? ", " : "") + "\"" + c +
                "\": {\"obscode\": \"" + c + "\"}";
        }
        write_file(path, codes + "}");
        test::check_eq(describe_content("obscodes.json", path),
            std::string("120 observatory codes"),
            "the list of observatory codes");
        write_file(path, "{\"Z01\": {\"obscode\": \"Z01\"}}");
        bool short_list = false;
        try {
            describe_content("obscodes.json", path);
        } catch (const std::runtime_error &) {
            short_list = true;
        }
        test::check(short_list, "a list of 1 observatory is refused");
    }
    write_file(path, "{\"response\": [{\"band\": \"G\"}]}");
    bool no_flag = false;
    try {
        describe_content("mag-band.json", path);
    } catch (const std::runtime_error &) {
        no_flag = true;
    }
    test::check(no_flag, "a band entry without its flags is refused");
    // Each kind refuses a file that is not of its kind: here a web page.
    write_file(path, "<html><body>Sorry: Page not Found</body></html>\n");
    for (const char *name : {"de440.bsp", "sb441-n16.bsp", "MPCORB.DAT.gz",
        "finals2000A.daily", "tai-utc.dat", "bulletinC.txt", "submit.xsd",
        "mag-band.json", "catalog-codes.json", "obscodes.json",
        "something.else"}) {
        bool threw = false;
        try {
            describe_content(name, path);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, std::string(name) + " refuses a web page");
    }
    std::filesystem::remove(path);
}

// fetch_file through file:// addresses under root: a first fetch installs and
// records the file, a file that never changes is not fetched twice, a damaged
// or cut file fails the check and is mended, an unfinished download is
// continued and a stale part discarded, a file put by hand is recorded without
// fetching, and a bad or absent download leaves the installed file alone. A
// file that changes is fetched anew each time.
void
test_fetch(const std::string &root)
{
    const std::string server = root + "/server";
    const std::string dir = root + "/data";
    std::filesystem::remove_all(server);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(server);
    const std::string content = spk_bytes(300000, 5);
    write_file(server + "/de440.bsp", content);

    Data_set fixed;
    fixed.id = "jpl";
    fixed.changes = false;
    fixed.files = {{"de440.bsp", "file://" + server + "/de440.bsp", "",
        ""}};
    const Data_file &file = fixed.files[0];
    Fetch_options options;
    long long last_seen = 0;
    options.progress = [&last_seen](long long now, long long) {
        last_seen = now;
    };

    test::check(file_status(dir, file).state == File_state::Missing,
        "missing before the fetch");
    std::string error;
    test::check_eq(server_size(file, options, error), 300000LL,
        "the size is known before fetching");

    const Fetch_result first = fetch_file(dir, fixed, file, options);
    test::check(first.ok && !first.already && !first.resumed &&
        first.bytes == 300000, "the first fetch installs it: " +
        first.detail);
    test::check_eq(read_file(dir + "/de440.bsp"), content,
        "the installed bytes are the server's");
    test::check(!std::filesystem::exists(dir + "/de440.bsp.part") &&
        !std::filesystem::exists(dir + "/de440.bsp.part.size"),
        "nothing unfinished is left");
    const File_status after = file_status(dir, file);
    test::check(after.state == File_state::Installed &&
        after.size == 300000 && !after.fetched.empty() &&
        !after.modified.empty(), "installed, with its dates");
    test::check_eq(after.sha256, sha256_of(content),
        "the digest recorded is the content's");
    test::check(check_file(dir, file).ok, "and it checks");

    // A file that never changes is not fetched twice.
    const Fetch_result again = fetch_file(dir, fixed, file, options);
    test::check(again.ok && again.already, "a second fetch does nothing");

    // 1 byte changed, the size kept: the digest tells.
    std::string flipped = content;
    flipped[150000] ^= 1;
    write_file(dir + "/de440.bsp", flipped);
    const Check_result bad_digest = check_file(dir, file);
    test::check(!bad_digest.ok && bad_digest.detail.find("SHA-256") !=
        std::string::npos, "a changed byte fails the check");
    // Cut short: the size tells, and a fetch puts it right.
    write_file(dir + "/de440.bsp", content.substr(0, 1000));
    test::check(file_status(dir, file).state == File_state::Changed,
        "a file of another size is seen as changed");
    test::check(!check_file(dir, file).ok, "and fails the check");
    const Fetch_result mended = fetch_file(dir, fixed, file, options);
    test::check(mended.ok && !mended.already &&
        read_file(dir + "/de440.bsp") == content, "a fetch mends it");

    // An unfinished download is continued.
    std::filesystem::remove(dir + "/de440.bsp");
    write_file(dir + "/de440.bsp.part", content.substr(0, 120000));
    write_file(dir + "/de440.bsp.part.size", "300000\n");
    test::check(file_status(dir, file).state == File_state::Partial &&
        file_status(dir, file).part_size == 120000,
        "an unfinished download is seen");
    const Fetch_result resumed = fetch_file(dir, fixed, file, options);
    test::check(resumed.ok && resumed.resumed &&
        read_file(dir + "/de440.bsp") == content,
        "and continued to the same bytes: " + resumed.detail);

    // A part left from a file of another size is not continued.
    std::filesystem::remove(dir + "/de440.bsp");
    write_file(dir + "/de440.bsp.part", std::string(50000, 'x'));
    write_file(dir + "/de440.bsp.part.size", "290000\n");
    const Fetch_result fresh = fetch_file(dir, fixed, file, options);
    test::check(fresh.ok && !fresh.resumed &&
        read_file(dir + "/de440.bsp") == content,
        "a stale part is discarded");

    // A file put there by hand is taken into the record, not fetched.
    const std::string other = root + "/data2";
    std::filesystem::remove_all(other);
    std::filesystem::create_directories(other);
    write_file(other + "/de440.bsp", content);
    test::check(file_status(other, file).state == File_state::Unrecorded,
        "a file put by hand is unrecorded");
    const Check_result by_hand = check_file(other, file);
    test::check(by_hand.ok && by_hand.detail.find("no digest") !=
        std::string::npos, "it checks by content, and says it has no "
        "digest");
    const Fetch_result adopted = fetch_file(other, fixed, file, options);
    test::check(adopted.ok && adopted.already &&
        file_status(other, file).state == File_state::Installed &&
        file_status(other, file).sha256 == sha256_of(content),
        "a fetch records it without fetching");

    // The server now holds something that is not the file: nothing is
    // installed over the good copy.
    write_file(server + "/de440.bsp",
        "<html>Sorry: Page not Found</html>" + std::string(1000, ' '));
    std::filesystem::remove(dir + "/de440.bsp");
    write_file(dir + "/de440.bsp", content);
    const Fetch_result refused = fetch_file(dir, fixed, file, options);
    test::check(!refused.ok && read_file(dir + "/de440.bsp") == content &&
        !std::filesystem::exists(dir + "/de440.bsp.part"),
        "a bad download is discarded and the installed file kept");

    // No such file on the server.
    std::filesystem::remove(server + "/de440.bsp");
    const Fetch_result absent = fetch_file(dir, fixed, file, options);
    test::check(!absent.ok && !absent.detail.empty(),
        "a file the server lacks is reported");
    test::check(read_file(dir + "/de440.bsp") == content,
        "and the installed file is untouched");
    test::check(last_seen >= 0, "progress was reported or not needed");

    // A file that changes is always fetched anew.
    Data_set moving;
    moving.id = "earth";
    moving.changes = true;
    moving.files = {{"finals2000A.daily",
        "file://" + server + "/finals2000A.daily", "", ""}};
    write_file(server + "/finals2000A.daily", finals_text(5, -0.1));
    const Fetch_result one =
        fetch_file(dir, moving, moving.files[0], options);
    test::check(one.ok && !one.same_content, "first copy: " + one.detail);
    const Fetch_result same =
        fetch_file(dir, moving, moving.files[0], options);
    test::check(same.ok && !same.already && same.same_content,
        "fetched again, found the same");
    // The same size, other values: fixed-width files change this way.
    write_file(server + "/finals2000A.daily", finals_text(5, -0.2));
    const Fetch_result newer =
        fetch_file(dir, moving, moving.files[0], options);
    test::check(newer.ok && !newer.same_content &&
        read_file(dir + "/finals2000A.daily") == finals_text(5, -0.2),
        "a new copy of the same size replaces the old");
    std::filesystem::remove_all(server);
    std::filesystem::remove_all(dir);
    std::filesystem::remove_all(other);
}

// The leap second table from fetched files under root: none without files, the
// bulletin setting how far it vouches, a later bulletin preferred to the
// built-in table, and a bulletin announcing a second the table lacks not used
// until the table holds it.
void
test_leap_table(const std::string &root)
{
    const std::string dir = root + "/leapdata";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::string note;
    test::check(!leap_table_from_data(dir, note).has_value() &&
        !note.empty(), "no files, no table, and why");
    const Leap_table built_in = Leap_table::built_in();
    test::check(best_leap_table(dir).confirmed_until() ==
        built_in.confirmed_until(), "with no files the built-in serves");

    write_file(dir + "/tai-utc.dat", k_tai_utc);
    write_file(dir + "/bulletinC.txt", bulletin(
        "NO leap second will be introduced at the end of December 2026."));
    const auto same = leap_table_from_data(dir, note);
    test::check(same.has_value() && same->confirmed_until() ==
        *parse_utc("2027-07-01T00:00:00"),
        "the bulletin sets how far the table vouches");
    test::check(same.has_value() && same->confirmed_until() ==
        built_in.confirmed_until(),
        "which for Bulletin C 72 is what the built-in states");
    test::check(same.has_value() &&
        same->lookup(*parse_utc("2027-03-01T00:00:00"))->seconds == 37 &&
        same->lookup(*parse_utc("2027-03-01T00:00:00"))->confirmed,
        "37 s in March 2027, confirmed");

    // A later bulletin vouches further, and is then preferred.
    write_file(dir + "/bulletinC.txt", bulletin(
        "NO leap second will be introduced at the end of June 2027."));
    const Leap_table best = best_leap_table(dir);
    test::check(best.confirmed_until() == *parse_utc("2028-01-01T00:00:00"),
        "a later bulletin is preferred to the built-in");
    test::check(best.lookup(*parse_utc("2027-10-01T00:00:00"))->confirmed &&
        !built_in.lookup(*parse_utc("2027-10-01T00:00:00"))->confirmed,
        "October 2027 is confirmed by it and not by the built-in");

    // A bulletin announcing a second the table lacks: no table from it.
    write_file(dir + "/bulletinC.txt", bulletin(
        "A positive leap second will be introduced at the end of June "
        "2027."));
    test::check(!leap_table_from_data(dir, note).has_value() &&
        note.find("does not hold") != std::string::npos,
        "a table without the announced second is not used");
    test::check(best_leap_table(dir).confirmed_until() ==
        built_in.confirmed_until(), "and the built-in serves");
    // With the second in the table it is.
    write_file(dir + "/tai-utc.dat", std::string(k_tai_utc) +
        " 2027 JUL  1 =JD 2461587.5  TAI-UTC=  38.0       S + (MJD - "
        "41317.) X 0.0      S\n");
    const auto stepped = leap_table_from_data(dir, note);
    test::check(stepped.has_value() &&
        stepped->lookup(*parse_utc("2027-07-01T00:00:00"))->seconds == 38 &&
        stepped->lookup(*parse_utc("2027-06-30T12:00:00"))->seconds == 37,
        "the announced second, once in the table");
    std::filesystem::remove_all(dir);
}

}  // namespace

// Runs the data set tests in a work folder made under argv[1] (the current
// folder by default) and removed at the end.
int
main(int argc, char **argv)
{
    const std::string root = std::filesystem::absolute(
        argc > 1 ? argv[1] : ".").string() + "/data_sets_test_work";
    std::filesystem::create_directories(root);
    test_registry();
    test_data_dir();
    test_contact();
    test_bulletin();
    test_content(root);
    test_fetch(root);
    test_leap_table(root);
    std::filesystem::remove_all(root);
    return test::test_result();
}
