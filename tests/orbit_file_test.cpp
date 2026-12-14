// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          orbit_file_test.cpp
// Purpose:       Tests of the orbit file reader on an invented file in
//                the MPC's layout: every field of a record, blank fields,
//                the header and the blank lines between sections, lines
//                that are not records, gzip, and the binary copy. With
//                OBJ_TEST_MPCORB naming the real file, every designation
//                in it must unpack and pack back to itself.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <zlib.h>

#include "designation.hpp"
#include "orbit_file.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr double k_degree = 3.14159265358979323846 / 180.0;

// One record in the MPC's columns. Every value is invented.
std::string
record_line(const char *packed, const char *h, const char *g,
    const char *epoch, double m, double peri, double node, double incl,
    double e, double n, double a, char u, int observations, int oppositions,
    unsigned flags, const char *readable, int last_observation)
{
    char text[256];
    std::snprintf(text, sizeof text,
        "%-7s %5s %5s %-5s %9.5f  %9.5f  %9.5f  %9.5f  %9.7f %11.8f %11.7f"
        "  %c %-9s %5d %3d %-9s %4.2f %-3s %-3s %-10s %04X %-28s%08d",
        packed, h, g, epoch, m, peri, node, incl, e, n, a, u, "E2026-AB1",
        observations, oppositions, "1990-2026", 0.55, "M-v", "3Ek",
        "Objectica", flags, readable, last_observation);
    return text;
}

struct Fixture {
    std::string text;
    std::string dashes;
};

// The text of an invented orbit file: 2 header lines, a blank line and a
// line of 160 dashes, then 5 records (1 cut off after column 160) with blank
// lines between sections, and 3 lines that are not records.
Fixture
make_file()
{
    Fixture f;
    f.dashes = std::string(160, '-');
    f.text =
        "An invented orbit file in the layout of MPCORB.DAT.\n"
        "Des'n     H     G   Epoch     M        Peri.      Node\n"
        "\n" + f.dashes + "\n";
    f.text += record_line("00007", " 5.51", " 0.15", "K2669", 12.34567,
        145.25, 259.5, 5.52, 0.2301234, 0.26751234, 2.3861234, '0', 7000,
        80, 0x0000, "(7) Invented", 20261101) + "\n";
    // Every number of this record fills its columns, so a reader whose
    // columns are 1 off loses a digit and gets a different value.
    f.text += record_line("~000t", "17.77", "-0.15", "K2669", 188.37216,
        235.30583, 138.78161, 120.66508, 0.7063586, 10.21645852,
        123.4567891, '0', 60712, 126, 0x9803, "(620055) Invented",
        20260213) + "\n";
    f.text += "\n";
    // Blank H and G, a letter for U, an older epoch.
    f.text += record_line("K06W00D", "     ", "     ", "K06BL", 1.0, 2.0,
        3.0, 4.0, 0.1, 0.5, 1.5, 'E', 9, 1, 0x0804, "2006 WD", 20061125) +
        "\n";
    f.text += "\n";
    f.text += record_line("_EH00c3", "20.44", " 0.15", "K2669", 92.92895,
        260.17831, 65.85953, 6.91515, 0.4536747, 0.27675593, 2.3320513, '9',
        12, 1, 0x2804, "2014 HK714", 20140425) + "\n";
    // A record cut off after column 160, as the format allows.
    f.text += record_line("00008", " 6.00", " 0.15", "K2669", 10.0, 20.0,
        30.0, 40.0, 0.05, 0.3, 2.2, '1', 100, 10, 0x0000, "(8) Invented",
        20260101).substr(0, 160) + "\n";
    // 3 lines that are not records.
    f.text += "too short to be a record\n";
    f.text += record_line("Ceres!!", " 3.00", " 0.15", "K2669", 10.0, 20.0,
        30.0, 40.0, 0.05, 0.3, 2.2, '1', 100, 10, 0, "bad designation",
        20260101) + "\n";
    f.text += record_line("00009", " 3.00", " 0.15", "K2669", 10.0, 20.0,
        30.0, 40.0, 1.2000000, 0.3, 2.2, '1', 100, 10, 0, "not closed",
        20260101) + "\n";
    return f;
}

// Writes the text to a file as it stands, replacing what was there.
void
write_plain(const std::string &path, const std::string &text)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

// Writes the text to a file compressed with gzip.
void
write_gzip(const std::string &path, const std::string &text)
{
    gzFile out = gzopen(path.c_str(), "wb");
    gzwrite(out, text.data(), static_cast<unsigned>(text.size()));
    gzclose(out);
}

// True when a and b differ by less than 1e-12.
bool
near(double a, double b)
{
    return std::fabs(a - b) < 1.0e-12;
}

// Checks a catalog read from the fixture: 5 records, 3 lines skipped, the
// header kept through the dashes, and every field of the records, with
// angles and mean motion in radians. `what` begins each check's message.
void
check_contents(const Orbit_catalog &c, const Fixture &f,
    const std::string &what)
{
    test::check_eq(c.records.size(), std::size_t(5), what + ": 5 records");
    test::check_eq(c.lines_skipped, 3L, what + ": 3 lines not records");
    test::check(c.header.find("An invented orbit file") == 0 &&
        c.header.size() > f.dashes.size() &&
        c.header.compare(c.header.size() - f.dashes.size(),
        f.dashes.size(), f.dashes) == 0,
        what + ": the header is kept through the dashes");
    if (c.records.size() != 5) {
        return;
    }
    const Orbit_record &a = c.records[0];
    test::check_eq(std::string(a.packed), std::string("00007"),
        what + ": designation");
    test::check_eq(a.epoch_jd_tt, 2461200.5, what + ": epoch");
    test::check(near(a.mean_anomaly, 12.34567 * k_degree) &&
        near(a.arg_perihelion, 145.25 * k_degree) &&
        near(a.ascending_node, 259.5 * k_degree) &&
        near(a.inclination, 5.52 * k_degree), what + ": angles in radians");
    test::check(near(a.eccentricity, 0.2301234) &&
        near(a.mean_motion, 0.26751234 * k_degree) &&
        near(a.semimajor_axis_au, 2.3861234),
        what + ": eccentricity, motion, axis");
    test::check(std::fabs(a.h - 5.51f) < 1e-6f &&
        std::fabs(a.g - 0.15f) < 1e-6f, what + ": H and G");
    test::check(a.observations == 7000 && a.oppositions == 80 &&
        a.last_observation == 20261101 && a.uncertainty == '0',
        what + ": counts, date, U");
    test::check(a.is_numbered() && !a.is_near_earth() &&
        a.orbit_type() == 0, what + ": numbered, not near-Earth");

    const Orbit_record &b = c.records[1];
    test::check(b.flags == 0x9803 && b.is_near_earth() &&
        b.orbit_type() == 3 && b.is_numbered(),
        what + ": flags of a numbered Apollo");
    test::check(near(b.mean_anomaly, 188.37216 * k_degree),
        what + ": mean anomaly, columns 27 to 35");
    test::check(near(b.arg_perihelion, 235.30583 * k_degree),
        what + ": perihelion, columns 38 to 46");
    test::check(near(b.ascending_node, 138.78161 * k_degree),
        what + ": node, columns 49 to 57");
    test::check(near(b.inclination, 120.66508 * k_degree),
        what + ": inclination, columns 60 to 68");
    test::check(near(b.eccentricity, 0.7063586),
        what + ": eccentricity, columns 71 to 79");
    test::check(near(b.mean_motion, 10.21645852 * k_degree),
        what + ": mean motion, columns 81 to 91");
    test::check(near(b.semimajor_axis_au, 123.4567891),
        what + ": semimajor axis, columns 93 to 103");
    test::check(std::fabs(b.h - 17.77f) < 1e-6f &&
        std::fabs(b.g + 0.15f) < 1e-6f,
        what + ": H and G, columns 9 to 13 and 15 to 19");
    test::check(b.observations == 60712 && b.oppositions == 126 &&
        b.last_observation == 20260213,
        what + ": counts and date filling their columns");

    const Orbit_record &blank = c.records[2];
    test::check(std::isnan(blank.h) && std::isnan(blank.g),
        what + ": blank H and G are not numbers");
    test::check(blank.uncertainty == 'E' && !blank.is_numbered() &&
        blank.epoch_jd_tt == 2454060.5, what + ": letter U, older epoch");

    test::check_eq(std::string(c.records[3].packed), std::string("_EH00c3"),
        what + ": extended designation");

    const Orbit_record &cut = c.records[4];
    test::check(cut.flags == 0 && cut.last_observation == 0 &&
        near(cut.semimajor_axis_au, 2.2),
        what + ": a record ending at column 160");
}

// The fixture's own record line must be 202 columns long with U, the flags
// and the epoch in their columns, so the tests stand on the MPC's layout.
void
test_fixture_layout(const Fixture &f)
{
    const std::string line = record_line("00007", " 5.51", " 0.15", "K2669",
        1.0, 2.0, 3.0, 4.0, 0.1, 0.2, 2.5, '0', 1, 1, 0, "x", 20260101);
    test::check_eq(line.size(), std::size_t(202), "a record is 202 columns");
    test::check(line[105] == '0' && line.substr(161, 4) == "0000" &&
        line.substr(20, 5) == "K2669", "U, flags and epoch in their columns");
    test::check(!f.text.empty(), "fixture made");
}

// The fixture read as plain text and as gzip must hold the same contents,
// with a problem reported for each of the 3 bad lines. An orbit is found by
// its packed designation, a file with no header is read, and a missing file
// or one with no record is an error.
void
test_reading(const std::string &dir, const Fixture &f)
{
    const std::string plain = dir + "/orbits.dat";
    const std::string zipped = dir + "/orbits.dat.gz";
    write_plain(plain, f.text);
    write_gzip(zipped, f.text);

    const Orbit_catalog c = read_orbit_file(plain);
    check_contents(c, f, "plain");
    test::check_eq(c.problems.size(), std::size_t(3), "3 problems reported");
    if (c.problems.size() == 3) {
        test::check(c.problems[0].find("shorter than 160") !=
            std::string::npos, "the short line, with why");
        test::check(c.problems[1].find("designation") != std::string::npos,
            "the bad designation, with why");
        test::check(c.problems[2].find("closed orbit") != std::string::npos,
            "the open orbit, with why");
    }
    check_contents(read_orbit_file(zipped), f, "gzip");

    const Orbit_record *found = find_orbit(c, "~000t");
    test::check(found != nullptr && found->observations == 60712,
        "found by packed designation");
    test::check(find_orbit(c, "99999") == nullptr, "absent");

    // A file with no header at all, as NEA.txt is.
    const std::string bare = dir + "/bare.txt";
    write_plain(bare, record_line("00010", " 9.00", " 0.15", "K2669", 1.0,
        2.0, 3.0, 4.0, 0.1, 0.2, 2.5, '0', 1, 1, 0, "(10)", 20260101) +
        "\n");
    const Orbit_catalog b = read_orbit_file(bare);
    test::check(b.records.size() == 1 && b.header.empty(),
        "a file with no header");

    bool threw = false;
    try {
        read_orbit_file(dir + "/absent.dat");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a missing file is an error");
    write_plain(dir + "/empty.dat", "nothing\n");
    threw = false;
    try {
        read_orbit_file(dir + "/empty.dat");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "a file with no record is an error");
}

// The first load reads the text and makes the binary copy, and the second
// reads the copy. A source of another size or time, a changed source, and a
// damaged copy must each be read anew from the text.
void
test_binary_copy(const std::string &dir, const Fixture &f)
{
    const std::string source = dir + "/copy_source.dat";
    const std::string copy = dir + "/copy_source.objorb";
    write_plain(source, f.text);
    std::filesystem::remove(copy);

    const Orbit_catalog first = load_orbit_catalog(source, copy);
    test::check(!first.from_binary_copy, "first read is from the text");
    test::check(std::filesystem::exists(copy), "the copy is made");
    check_contents(first, f, "first read");

    const Orbit_catalog second = load_orbit_catalog(source, copy);
    test::check(second.from_binary_copy, "second read is from the copy");
    check_contents(second, f, "from the copy");

    // The copy is tied to the source's size and to its time, each alone:
    // a source of another size with the old time is read anew, and so is
    // one of the same size with a new time.
    const auto stamp = std::filesystem::last_write_time(source);
    write_plain(source, f.text + "\n");
    std::filesystem::last_write_time(source, stamp);
    test::check(!load_orbit_catalog(source, copy).from_binary_copy,
        "another size with the same time is read anew");
    test::check(load_orbit_catalog(source, copy).from_binary_copy,
        "and its copy then serves");
    std::filesystem::last_write_time(source,
        stamp + std::chrono::seconds(5));
    test::check(!load_orbit_catalog(source, copy).from_binary_copy,
        "the same size with another time is read anew");

    // A changed source must not be answered from the old copy.
    write_plain(source, f.text + record_line("00011", " 9.00", " 0.15",
        "K2669", 1.0, 2.0, 3.0, 4.0, 0.1, 0.2, 2.5, '0', 1, 1, 0, "(11)",
        20260101) + "\n");
    const Orbit_catalog third = load_orbit_catalog(source, copy);
    test::check(!third.from_binary_copy && third.records.size() == 6,
        "a changed file is read anew");

    // Nor a damaged copy.
    {
        std::ofstream damage(copy, std::ios::binary | std::ios::trunc);
        damage << "not a copy";
    }
    const Orbit_catalog fourth = load_orbit_catalog(source, copy);
    test::check(!fourth.from_binary_copy && fourth.records.size() == 6,
        "a damaged copy is ignored and replaced");
    test::check(load_orbit_catalog(source, copy).from_binary_copy,
        "and the replacement serves");
}

// Every designation in the real file must unpack, and pack back to what
// the file holds. Skipped when the file is not named.
void
test_real_file()
{
    const char *path = std::getenv("OBJ_TEST_MPCORB");
    if (path == nullptr || *path == 0) {
        return;
    }
    const Orbit_catalog c = read_orbit_file(path);
    long broken = 0;
    for (const Orbit_record &r : c.records) {
        const std::optional<std::string> readable =
            unpack_designation(r.packed);
        if (!readable || pack_designation(*readable).value_or("") !=
            r.packed) {
            ++broken;
        }
    }
    test::check_eq(c.lines_skipped, 0L, "real file: every line understood");
    test::check_eq(broken, 0L,
        "real file: every designation packs back to itself");
    test::check(c.records.size() > 1000000, "real file: over a million");
}

}  // namespace

// Runs the orbit file tests in a folder under the system's temporary folder,
// removed at the end. OBJ_TEST_MPCORB, when set, names the real file.
int
main()
{
    const std::string dir = (std::filesystem::temp_directory_path() /
        "objectica_orbit_file_test").string();
    std::filesystem::create_directories(dir);
    const Fixture f = make_file();
    test_fixture_layout(f);
    test_reading(dir, f);
    test_binary_copy(dir, f);
    test_real_file();
    std::filesystem::remove_all(dir);
    return test::test_result();
}
