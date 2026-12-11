// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/catalog_cache_test.cpp
// Purpose:       Tests the catalog cache: which stored field serves a request,
//                and that damaged or foreign files are passed over.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "catalog_cache.hpp"
#include "fits_fixture.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

std::vector<Catalog_row>
some_rows(int count)
{
    std::vector<Catalog_row> rows(count);
    for (int i = 0; i < count; ++i) {
        rows[i].source_id = 1000 + i;
        rows[i].ra_deg = 80.0 + 0.01 * i;
        rows[i].dec_deg = -5.0;
        rows[i].g_mag = 12.0 + i;
    }
    return rows;
}

Cache_entry
field(double ra, double dec, double radius, double faintest)
{
    Cache_entry e;
    e.catalog = "Gaia3";
    e.ra_deg = ra;
    e.dec_deg = dec;
    e.radius_deg = radius;
    e.faintest = faintest;
    e.fetched = "2026-12-10T00:00:00Z";
    e.origin = "a test";
    return e;
}

Cone
ask(double ra, double dec, double radius, double faintest)
{
    Cone c;
    c.ra_deg = ra;
    c.dec_deg = dec;
    c.radius_deg = radius;
    c.faintest = faintest;
    return c;
}

void
test_cache()
{
    const std::string dir = test::temp_path("catalog_cache");
    std::filesystem::remove_all(dir);
    test::check(list_cache(dir).empty(), "a missing folder holds nothing");
    test::check(!find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 0.5, 17.0)),
        "and serves nothing");

    const std::string big = write_cache_entry(dir,
        field(80.0, -5.0, 1.2, 19.0), some_rows(5));
    test::check(std::filesystem::exists(big), "the field is on disk");
    test::check_eq(list_cache(dir).size(), std::size_t(1), "1 field held");

    auto hit = find_in_cache(dir, "Gaia3", ask(80.1, -5.1, 1.0, 17.0));
    test::check(hit.has_value(), "a field inside the stored one is served");
    if (hit) {
        test::check_eq(hit->path, big, "from that file");
        test::check_eq(hit->origin, std::string("a test"), "origin kept");
        test::check_eq(read_cache_entry(*hit).size(), std::size_t(5),
            "with its 5 rows");
    }
    test::check(!find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 1.0, 19.5)),
        "not when fainter stars are asked for than were stored");
    test::check(!find_in_cache(dir, "Gaia3", ask(80.3, -5.0, 1.0, 17.0)),
        "not when the field reaches past the stored one");
    test::check(!find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 1.195, 17.0)),
        "not within the allowance for stars that moved across the edge");
    test::check(find_in_cache(dir, "Gaia3",
        ask(80.0, -5.0, 1.185, 17.0)).has_value(),
        "just inside that allowance it is");
    test::check(!find_in_cache(dir, "Gaia3E", ask(80.0, -5.0, 0.5, 17.0)),
        "not for another catalog");

    // Of 2 fields that hold the request, the smaller is read.
    const std::string small = write_cache_entry(dir,
        field(80.0, -5.0, 0.6, 18.0), some_rows(2));
    hit = find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 0.5, 17.0));
    test::check(hit && hit->path == small, "the smaller field that fits");
    hit = find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 0.5, 18.5));
    test::check(hit && hit->path == big,
        "the larger one when the smaller is not faint enough");

    // Files that are not fields are passed over, and no partial file is
    // left behind by a write.
    {
        std::ofstream junk(dir + "/notes.csv");
        junk << "ra,dec\n1,2\n";
        std::ofstream cut(dir + "/cut.csv");
        cut << "# objectica catalog field 1\n# catalog=Gaia3\n";
    }
    test::check_eq(list_cache(dir).size(), std::size_t(2),
        "a foreign file and a cut-off one are not fields");
    std::size_t parts = 0;
    for (const auto &item : std::filesystem::directory_iterator(dir)) {
        parts += item.path().string().find(".part") != std::string::npos;
    }
    test::check_eq(parts, std::size_t(0), "no partial file remains");

    // Writing the same field again replaces it.
    write_cache_entry(dir, field(80.0, -5.0, 0.6, 18.0), some_rows(3));
    hit = find_in_cache(dir, "Gaia3", ask(80.0, -5.0, 0.5, 17.0));
    test::check(hit && read_cache_entry(*hit).size() == 3,
        "a field stored again is replaced");
    std::filesystem::remove_all(dir);
}

}  // namespace

int
main()
{
    test_cache();
    return test::test_result();
}
