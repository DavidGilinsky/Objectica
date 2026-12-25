// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          grappa_catalog_test.cpp
// Purpose:       Tests of the GRAPPA3E reader: a record decoded by its
//                published layout, the files a field needs, fields served
//                from invented files and compared with the stars put in,
//                and what is said when a file is missing or damaged.
// Created:       2026-12-11
// Last Modified: 2026-12-19
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "fits_fixture.hpp"
#include "grappa_catalog.hpp"
#include "grappa_fixture.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when got is within tolerance of want.
bool
near(double got, double want, double tolerance)
{
    return std::fabs(got - want) <= tolerance;
}

// A record put together byte by byte from the documentation's table, so
// the reader is held to the published layout and not to this project's
// own writer.
void
test_layout()
{
    unsigned char b[52] = {0};
    // Source_id 0x0102030405060708, least significant byte first.
    for (int i = 0; i < 8; ++i) {
        b[i] = static_cast<unsigned char>(8 - i);
    }
    // RA: 10 degrees is 36000000 mas (0x02255100), and 125 units of 4
    // millionths, half a thousandth.
    b[8] = 0x00;
    b[9] = 0x51;
    b[10] = 0x25;
    b[11] = 0x02;
    b[12] = 125;
    b[13] = 16;         // e_RA 0.16 mas
    // DEC + 90: 100 degrees is 360000000 mas (0x15752A00).
    b[15] = 0x00;
    b[16] = 0x2A;
    b[17] = 0x75;
    b[18] = 0x15;
    b[19] = 0;
    b[20] = 17;         // e_DEC 0.17 mas
    // PM_RA +669 and PM_DEC -10205 millionths a year (0xFFFFD823).
    b[26] = 0x9D;
    b[27] = 0x02;
    b[30] = 207;
    b[32] = 0x23;
    b[33] = 0xD8;
    b[34] = 0xFF;
    b[35] = 0xFF;
    b[36] = 202;
    b[38] = 9;          // RUWE 0.9
    // Flags: motion, G and RP present, BP not; duplicated.
    b[39] = 2 | 16 | 64 | 128;
    // G 19.1207 is 191207 (0x2EAE7), with an uncertainty of 22 above bit
    // 18: 22 << 18 = 0x580000.
    b[40] = 0xE7;
    b[41] = 0xEA;
    b[42] = 0x5A;
    b[43] = 0x00;
    // RP 18.1041 is 181041 (0x2C331).
    b[48] = 0x31;
    b[49] = 0xC3;
    b[50] = 0x02;
    const Catalog_row row = decode_grappa_record(b);
    test::check(row.source_id == 0x0102030405060708LL, "source_id");
    test::check(near(row.ra_deg, 10.0 + 0.5 / 3.6e6, 1e-12),
        "RA and its remainder, got " + std::to_string(row.ra_deg));
    test::check(near(row.dec_deg, 10.0, 1e-12), "Dec is stored plus 90");
    test::check(near(row.ra_error_mas, 0.16, 1e-12) &&
        near(row.dec_error_mas, 0.17, 1e-12), "position uncertainties");
    test::check(near(row.pm_ra_mas_yr, 0.669, 1e-12) &&
        near(row.pm_dec_mas_yr, -10.205, 1e-12),
        "proper motions, a negative one among them, got " +
        std::to_string(row.pm_dec_mas_yr));
    test::check(near(row.pm_ra_error, 0.207, 1e-12) &&
        near(row.pm_dec_error, 0.202, 1e-12),
        "their uncertainties");
    // RUWE is in tenths with the rest cut off: 9 is 0.9 up to 1.0, and
    // 14 is 1.4 up to 1.5, which the full catalog's test of "over 1.4"
    // nearly always passes.
    test::check(near(row.ruwe, 0.95, 1e-12), "RUWE 9 reads as 0.95");
    b[38] = 14;
    test::check(decode_grappa_record(b).ruwe > k_ruwe_limit,
        "RUWE 14 counts as over the limit of 1.4");
    b[38] = 13;
    test::check(decode_grappa_record(b).ruwe < k_ruwe_limit,
        "and 13 as under it");
    b[38] = 9;
    test::check(near(row.g_mag, 19.1207, 1e-9),
        "G is the low 18 bits, the uncertainty above them left out, got " +
        std::to_string(row.g_mag));
    test::check(std::isnan(row.bp_mag) && near(row.rp_mag, 18.1041, 1e-9),
        "a magnitude whose flag is off is absent");
    test::check(row.duplicated && row.epoch_year == 2016.0,
        "the duplicated mark, and the epoch");

    // A star with a position only.
    b[39] = 16;
    const Catalog_row bare = decode_grappa_record(b);
    test::check(std::isnan(bare.pm_ra_mas_yr) &&
        std::isnan(bare.pm_dec_mas_yr) && std::isnan(bare.ruwe) &&
        !bare.duplicated, "no motion flag: no proper motion and no RUWE");
}

// The fixture's writer and the reader agree, to the catalog's precision.
void
test_round_trip()
{
    Catalog_row row;
    row.source_id = 1729382222550672128LL;
    row.ra_deg = 241.926341524444470;
    row.dec_deg = 89.990051966666670;
    row.ra_error_mas = 0.16;
    row.dec_error_mas = 0.17;
    row.pm_ra_mas_yr = 0.669;
    row.pm_dec_mas_yr = -10.205;
    row.pm_ra_error = 0.207;
    row.pm_dec_error = 0.202;
    row.ruwe = 0.9;
    row.g_mag = 19.1207;
    row.bp_mag = 20.1831;
    row.rp_mag = 18.1041;
    unsigned char bytes[52];
    grappa_fixture::encode(row, bytes);
    const Catalog_row back = decode_grappa_record(bytes);
    // 4 millionths of an arcsecond is 1.1e-9 degree.
    test::check(back.source_id == row.source_id &&
        near(back.ra_deg, row.ra_deg, 1.2e-9) &&
        near(back.dec_deg, row.dec_deg, 1.2e-9),
        "the most northern star of the documentation's example");
    test::check(near(back.g_mag, 19.1207, 1e-9) &&
        near(back.bp_mag, 20.1831, 1e-9) &&
        near(back.rp_mag, 18.1041, 1e-9) &&
        near(back.pm_dec_mas_yr, -10.205, 1e-9) &&
        near(back.ruwe, 0.95, 1e-9), "magnitudes, motion and RUWE");
}

// grappa_zone_path gives the file of a square degree, with 1 file for each
// polar cap. The 10 archives of grappa_bands cover every directory once with
// declinations that follow from the directory numbers, and grappa_band_of names
// the archive a file comes in.
void
test_paths_and_bands()
{
    test::check_eq(grappa_zone_path("/cat", {25, 22}),
        std::string("/cat/25/22-25"), "the documentation's example file");
    test::check_eq(grappa_zone_path("/cat", {132, 0}),
        std::string("/cat/132/0-132"), "numbers are not padded");
    test::check_eq(grappa_zone_path("/cat", {0, 0}),
        std::string("/cat/S85-90"), "the south cap is 1 file");
    test::check_eq(grappa_zone_path("/cat", {175, 77}),
        std::string("/cat/N85-90"), "and the north cap");

    const std::vector<Grappa_band> &bands = grappa_bands();
    test::check_eq(bands.size(), static_cast<std::size_t>(10),
        "10 archives");
    bool whole = bands.front().first_dir == 5 &&
        bands.back().last_dir == 174 && bands.front().south_cap &&
        bands.back().north_cap;
    for (std::size_t i = 1; i < bands.size(); ++i) {
        whole = whole && bands[i].first_dir == bands[i - 1].last_dir + 1 &&
            bands[i].dec_low == bands[i - 1].dec_high;
    }
    for (const Grappa_band &band : bands) {
        // A directory's number is its southern edge plus 90.
        whole = whole && (band.south_cap ? band.dec_low == -90.0 :
            band.dec_low == band.first_dir - 90.0) &&
            (band.north_cap ? band.dec_high == 90.0 :
            band.dec_high == band.last_dir - 89.0);
    }
    test::check(whole, "the archives cover every directory once, and "
        "their declinations follow from the directory numbers");
    test::check(grappa_band_of({132, 35}).file ==
        "GRAPPA3E_128-174+Zone Nord.7z" &&
        grappa_band_of({175, 0}).file == "GRAPPA3E_128-174+Zone Nord.7z" &&
        grappa_band_of({0, 0}).file == "GRAPPA3E_005-025+Zone Sud.7z" &&
        grappa_band_of({86, 359}).file == "GRAPPA3E_086-105.7z",
        "the archive a file comes in");
}

// Every star within a cone lies in one of the files named for it.
void
test_zones()
{
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const double cases[][3] = {{35.3, 42.3, 1.2}, {0.4, 10.0, 0.9},
        {359.7, -33.0, 1.5}, {120.0, 84.6, 1.0}, {200.0, 88.5, 1.0},
        {10.0, -89.5, 1.2}, {77.0, 0.2, 0.8}, {180.0, 60.0, 5.0},
        {300.0, -84.2, 2.0}, {45.0, 89.99, 0.3}};
    int missed = 0;
    int checked = 0;
    for (const auto &c : cases) {
        std::set<std::string> named;
        for (const Grappa_zone &zone : grappa_zones(c[0], c[1], c[2])) {
            named.insert(grappa_zone_path("", zone));
        }
        for (int i = 0; i < 4000; ++i) {
            // A point in a box around the cone, kept if within it.
            double dec = c[1] + (2.0 * unit(rng) - 1.0) * c[2];
            if (dec > 90.0 || dec < -90.0) {
                continue;
            }
            double ra = 360.0 * unit(rng);
            if (unit(rng) < 0.8) {
                const double span = std::min(180.0, 3.0 * c[2] /
                    std::max(0.01, std::cos(dec * 0.017453292519943295)));
                ra = std::fmod(c[0] + (2.0 * unit(rng) - 1.0) * span +
                    720.0, 360.0);
            }
            if (angular_separation_deg(c[0], c[1], ra, dec) > c[2]) {
                continue;
            }
            Grappa_zone zone;
            zone.dec_dir = static_cast<int>(std::floor(dec + 90.0));
            zone.ra_cell = static_cast<int>(std::floor(ra)) % 360;
            ++checked;
            missed += named.count(grappa_zone_path("", zone)) == 0;
        }
    }
    test::check(checked > 5000 && missed == 0,
        "no point of any cone falls outside its files: " +
        std::to_string(missed) + " of " + std::to_string(checked));
    test::check_eq(grappa_zones(35.3, 42.3, 0.2).size(),
        static_cast<std::size_t>(1), "a small field needs 1 file");
    test::check(grappa_zones(35.3, 42.3, 1.2).size() <= 20,
        "a frame's field needs a handful, got " +
        std::to_string(grappa_zones(35.3, 42.3, 1.2).size()));
    test::check_eq(grappa_zones(45.0, 89.99, 0.3).size(),
        static_cast<std::size_t>(1), "a field at the pole needs the cap");
}

// count invented stars in a box about (ra, dec) that reaches spread degrees
// each way on the sky, of G from 9 to 21, with proper motions up to 200 mas a
// year either way. Every 11th has no proper motion or RUWE, every 13th no BP,
// every 17th no G, and every 19th is marked duplicated.
std::vector<Catalog_row>
invented_stars(unsigned seed, double ra, double dec, double spread, int count)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<Catalog_row> rows;
    for (int i = 0; i < count; ++i) {
        Catalog_row row;
        row.source_id = 7000000000LL + i;
        row.dec_deg = std::max(-89.9999, std::min(89.9999,
            dec + (2.0 * unit(rng) - 1.0) * spread));
        row.ra_deg = std::fmod(ra + (2.0 * unit(rng) - 1.0) * spread /
            std::max(0.02, std::cos(row.dec_deg * 0.017453292519943295)) +
            720.0, 360.0);
        row.ra_error_mas = 0.05 + 0.5 * unit(rng);
        row.dec_error_mas = 0.05 + 0.5 * unit(rng);
        row.g_mag = 9.0 + 12.0 * unit(rng);
        row.bp_mag = row.g_mag + 0.5;
        row.rp_mag = row.g_mag - 0.6;
        row.ruwe = 0.8 + 1.0 * unit(rng);
        row.pm_ra_mas_yr = 400.0 * (unit(rng) - 0.5);
        row.pm_dec_mas_yr = 400.0 * (unit(rng) - 0.5);
        row.pm_ra_error = 0.1;
        row.pm_dec_error = 0.1;
        if (i % 11 == 0) {
            row.pm_ra_mas_yr = std::nan("");
            row.pm_dec_mas_yr = std::nan("");
            row.pm_ra_error = std::nan("");
            row.pm_dec_error = std::nan("");
            row.ruwe = std::nan("");
        }
        if (i % 13 == 0) {
            row.bp_mag = std::nan("");
        }
        if (i % 17 == 0) {
            row.g_mag = std::nan("");
        }
        row.duplicated = i % 19 == 0;
        rows.push_back(row);
    }
    return rows;
}

// A field served from files holds the stars that were put in, chosen and
// moved as the catalog interface promises.
void
test_cone()
{
    const double fields[][3] = {{35.3, 42.3, 1.1}, {0.2, -12.0, 0.9},
        {210.0, 88.0, 1.5}, {150.0, 84.7, 0.8}};
    int n = 0;
    for (const auto &f : fields) {
        const std::string dir =
            test::temp_path("grappa" + std::to_string(n++));
        std::filesystem::remove_all(dir);
        const std::vector<Catalog_row> rows =
            invented_stars(40 + n, f[0], f[1], 2.5, 6000);
        grappa_fixture::write_catalog(dir, rows);
        grappa_fixture::fill_zones(dir, f[0], f[1], f[2] + 0.5);

        Cone request;
        request.ra_deg = f[0];
        request.dec_deg = f[1];
        request.radius_deg = f[2];
        request.faintest = 18.0;
        request.epoch_year = 2026.9;
        Grappa_catalog catalog({dir});
        const Cone_result got = catalog.cone(request);
        // What the stars put in give, with each value as the file can
        // hold it.
        std::vector<Catalog_row> stored;
        for (const Catalog_row &row : rows) {
            unsigned char bytes[52];
            grappa_fixture::encode(row, bytes);
            stored.push_back(decode_grappa_record(bytes));
        }
        const std::vector<Reference_star> want =
            select_cone(stored, request);
        const std::string label = "field " + std::to_string(n) + ": ";
        test::check(want.size() > 100 && got.stars.size() == want.size(),
            label + std::to_string(got.stars.size()) + " stars for " +
            std::to_string(want.size()));
        bool same = got.stars.size() == want.size();
        for (std::size_t i = 0; same && i < want.size(); ++i) {
            same = got.stars[i].source_id == want[i].source_id &&
                got.stars[i].ra_deg == want[i].ra_deg &&
                got.stars[i].dec_deg == want[i].dec_deg &&
                got.stars[i].flags == want[i].flags &&
                got.stars[i].g_mag == want[i].g_mag;
        }
        test::check(same, label + "the same stars, brightest first, moved "
            "to the date asked for");
        bool marked = false;
        for (const Reference_star &star : got.stars) {
            marked = marked || (star.flags & k_ref_no_proper_motion) != 0;
            if (!(star.g_mag <= 18.0)) {
                same = false;
            }
        }
        test::check(same && marked, label + "none fainter than asked for, "
            "and stars without a proper motion marked");
        test::check(got.origin.find(dir) != std::string::npos &&
            got.origin.find("file") != std::string::npos && !got.from_cache,
            label + "the origin names the folder: " + got.origin);
        std::filesystem::remove_all(dir);
    }
    test::check_eq(Grappa_catalog({"/x"}).mpc_name(), std::string("Gaia3E"),
        "the MPC's name for the early third release");
}

// A cone needing a file that is not there is refused, naming the file's
// archive, and grappa_band_state counts a band's files present. A file that is
// no whole number of 52-byte records, and a catalog with no folder set, are
// refused.
void
test_missing()
{
    const std::string dir = test::temp_path("grappa_missing");
    std::filesystem::remove_all(dir);
    grappa_fixture::write_catalog(dir,
        invented_stars(60, 35.3, 42.3, 0.3, 200));
    Cone request;
    request.ra_deg = 35.3;
    request.dec_deg = 42.3;
    request.radius_deg = 1.1;
    request.faintest = 18.0;
    Grappa_catalog catalog({dir});
    std::string said;
    try {
        catalog.cone(request);
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("is not there") != std::string::npos &&
        said.find("GRAPPA3E_128-174+Zone Nord.7z") != std::string::npos,
        "a missing file is named with its archive: " + said);

    // Only part of the band installed is seen as that.
    const Grappa_band_state state =
        grappa_band_state(dir, grappa_bands().back());
    test::check(state.expected == 48 && state.present >= 1 &&
        state.present < 5, "the band's state: " +
        std::to_string(state.present) + " of " +
        std::to_string(state.expected));
    test::check(grappa_band_state(dir, grappa_bands().front()).present == 0,
        "another band has nothing");

    // A file cut short.
    grappa_fixture::fill_zones(dir, 35.3, 42.3, 1.6);
    {
        std::ofstream out(grappa_zone_path(dir, {132, 35}),
            std::ios::binary | std::ios::app);
        out.write("abc", 3);
    }
    said.clear();
    try {
        catalog.cone(request);
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("52-byte records") != std::string::npos,
        "a file that is no whole number of records: " + said);
    std::filesystem::remove_all(dir);

    said.clear();
    try {
        Grappa_catalog({""}).cone(request);
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("no folder is set") != std::string::npos,
        "no folder: " + said);
}

// A field is covered when every zone file its cone needs is on disk;
// otherwise the archives that would bring the missing files are named,
// each once and south first.
void
test_missing_archives()
{
    const std::string dir = test::temp_path("grappa_cover");
    std::filesystem::remove_all(dir);
    // Nothing on disk: a field across the edge of 2 archives (declination
    // -18 divides them) needs both, the southern one named first.
    const std::vector<std::string> both =
        grappa_missing_archives(dir, 178.5, -18.2, 1.0);
    test::check(both.size() == 2 && both[0] == "GRAPPA3E_063-071.7z" &&
        both[1] == "GRAPPA3E_072-085.7z", "a field over 2 archives names "
        "both: " + std::to_string(both.size()));
    // Only the northern zones on disk: the southern archive remains.
    grappa_fixture::fill_zones(dir, 178.5, -16.9, 1.0);
    const std::vector<std::string> south =
        grappa_missing_archives(dir, 178.5, -18.2, 1.0);
    test::check(south.size() == 1 && south[0] == "GRAPPA3E_063-071.7z",
        "the archive of the missing zones alone is named");
    // Every zone on disk: nothing is missing, and a field wholly within
    // what is there was never missing anything.
    grappa_fixture::fill_zones(dir, 178.5, -18.2, 1.0);
    test::check(grappa_missing_archives(dir, 178.5, -18.2, 1.0).empty(),
        "a field whose zones are all on disk is covered");
    test::check(grappa_missing_archives(dir, 178.5, -16.9, 0.5).empty(),
        "a smaller field within them is covered");
    // 1 file of the cone taken away is enough.
    std::filesystem::remove(grappa_zone_path(dir, {71, 178}));
    test::check(grappa_missing_archives(dir, 178.5, -18.2, 1.0).size() == 1,
        "1 zone file missing leaves the field uncovered");
    // No folder at all.
    test::check(grappa_missing_archives("", 10.0, 50.0, 0.5).size() == 1,
        "no folder: the field's archive is missing");
    std::filesystem::remove_all(dir);
}

}  // namespace

// Runs the GRAPPA3E tests on records and files written here in temporary
// folders. Takes no arguments.
int
main()
{
    test_layout();
    test_round_trip();
    test_paths_and_bands();
    test_zones();
    test_cone();
    test_missing();
    test_missing_archives();
    return test::test_result();
}
