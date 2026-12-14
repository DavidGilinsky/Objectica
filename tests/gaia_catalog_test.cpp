// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/gaia_catalog_test.cpp
// Purpose:       Tests the Gaia catalog against a stand-in for the query
//                service: what is sent, the cache before the network, the
//                off-by-default rule, and refusal of a cut-short table. No
//                network is used and every star is invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "catalog_cache.hpp"
#include "catalog_rows.hpp"
#include "fits_fixture.hpp"
#include "gaia_catalog.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// Answers a count query with `count` and a table query with `table`, and
// keeps what it was sent.
class Fake_service : public Http {
public:
    // Records the address and the form, then answers with the status set: a
    // count for a COUNT(*) query, the table for any other, and an error with no
    // body when the status is 0.
    Http_response
    post_form(const std::string &url, const Form_fields &fields,
        double) override
    {
        urls.push_back(url);
        sent.push_back(fields);
        Http_response out;
        out.status = status;
        if (status == 0) {
            out.error = "could not resolve host";
            return out;
        }
        std::string query;
        for (const auto &f : fields) {
            if (f.first == "QUERY") {
                query = f.second;
            }
        }
        if (query.find("COUNT(*)") != std::string::npos) {
            out.body = "stars\n" + std::to_string(count) + "\n";
        } else {
            out.body = table;
        }
        return out;
    }

    long status = 200;
    long count = 0;
    std::string table;
    std::vector<std::string> urls;
    std::vector<Form_fields> sent;
};

// The value of the form field of that name, or an empty text when there is
// none.
std::string
field_value(const Form_fields &fields, const std::string &name)
{
    for (const auto &f : fields) {
        if (f.first == name) {
            return f.second;
        }
    }
    return "";
}

// 4 invented stars at right ascension 120 degrees, with G of 15, 12, 18.5 and
// 13 and both colors.
std::vector<Catalog_row>
invented_field()
{
    // 4 stars near (120, +30): 3 within half a degree, 1 a degree out.
    std::vector<Catalog_row> rows(4);
    const double dec[] = {30.0, 30.2, 30.45, 31.0};
    const double g[] = {15.0, 12.0, 18.5, 13.0};
    for (int i = 0; i < 4; ++i) {
        rows[i].source_id = 7000 + i;
        rows[i].ra_deg = 120.0;
        rows[i].dec_deg = dec[i];
        rows[i].g_mag = g[i];
        rows[i].bp_mag = g[i] + 0.3;
        rows[i].rp_mag = g[i] - 0.4;
        rows[i].ruwe = 1.0;
    }
    return rows;
}

// The field every test asks for: half a degree about (120, +30), to magnitude
// 17, at 2026.9.
Cone
request()
{
    Cone c;
    c.ra_deg = 120.0;
    c.dec_deg = 30.0;
    c.radius_deg = 0.5;
    c.faintest = 17.0;
    c.epoch_year = 2026.9;
    return c;
}

// True when the catalog refuses that field with a message that holds expect. A
// refusal in other words is printed and counts as false.
bool
refused(Gaia_catalog &catalog, const std::string &expect)
{
    try {
        catalog.cone(request());
    } catch (const std::runtime_error &e) {
        if (std::string(e.what()).find(expect) == std::string::npos) {
            std::cerr << "refused with: " << e.what() << '\n';
            return false;
        }
        return true;
    }
    return false;
}

// gaia_cone_query names the table, the cone, the magnitude limit and the
// columns, and its count form opens with SELECT COUNT(*).
void
test_query()
{
    const std::string q = gaia_cone_query("gaiadr3.gaia_source", request(),
        false);
    test::check(q.find("FROM gaiadr3.gaia_source") != std::string::npos,
        "the table");
    test::check(q.find("CIRCLE('ICRS',120.0000000,30.0000000,0.50000)") !=
        std::string::npos, "the cone");
    test::check(q.find("phot_g_mean_mag+0<=17.000") != std::string::npos,
        "the magnitude limit, in the form the service answers in time");
    test::check(q.find(k_gaia_columns) != std::string::npos, "the columns");
    test::check(gaia_cone_query("t", request(), true).rfind(
        "SELECT COUNT(*) AS stars FROM t WHERE", 0) == 0, "the count");
}

// With settings as they come, a field not in the cache is refused and nothing
// is sent. The same holds with online set and no service to ask.
void
test_off_by_default()
{
    const std::string dir = test::temp_path("gaia_off");
    std::filesystem::remove_all(dir);
    Fake_service service;
    Gaia_settings settings;
    settings.cache_dir = dir;
    test::check(!settings.online, "asking a service is off unless set");
    Gaia_catalog catalog(settings, &service);
    test::check(refused(catalog, "turned off"),
        "a field not in the cache is refused, with the way to allow it");
    test::check_eq(service.sent.size(), std::size_t(0),
        "and nothing was sent");

    settings.online = true;
    Gaia_catalog no_door(settings, nullptr);
    test::check(refused(no_door, "turned off"), "nor with no way out");
}

// A first request sends 2 queries (the count, then the table, in a form of 4
// fields) for a cone wider and deeper than asked, stores the field, and returns
// the 2 stars inside and bright enough, brightest first. The same field and a
// nearby one then come from the cache with nothing sent, also with the service
// turned off.
void
test_fetch_then_cache()
{
    const std::string dir = test::temp_path("gaia_fetch");
    std::filesystem::remove_all(dir);
    Fake_service service;
    service.table = write_catalog_csv(invented_field());
    service.count = 4;
    Gaia_settings settings;
    settings.online = true;
    settings.url = "https://catalog.example/tap";
    settings.cache_dir = dir;
    Gaia_catalog catalog(settings, &service);

    const Cone_result first = catalog.cone(request());
    test::check(!first.from_cache, "the first time comes from the service");
    test::check_eq(first.origin, std::string("https://catalog.example/tap"),
        "and says so");
    test::check_eq(service.sent.size(), std::size_t(2),
        "2 requests: the count, then the table");
    test::check(first.stars.size() == 2 && first.stars[0].g_mag == 12.0 &&
        first.stars[1].g_mag == 15.0,
        "the 2 stars inside the cone and bright enough, brightest first");
    if (service.sent.size() == 2) {
        test::check_eq(service.urls[1],
            std::string("https://catalog.example/tap/sync"), "the address");
        const Form_fields &form = service.sent[1];
        // Requirement R-813: the form holds the query and nothing else.
        test::check_eq(form.size(), std::size_t(4), "4 form fields");
        test::check_eq(field_value(form, "REQUEST"), std::string("doQuery"),
            "REQUEST");
        test::check_eq(field_value(form, "LANG"), std::string("ADQL"),
            "LANG");
        test::check_eq(field_value(form, "FORMAT"), std::string("csv"),
            "FORMAT");
        const std::string q = field_value(form, "QUERY");
        // Asked 0.5 degree to 17; fetched with the margin, the allowance
        // for motion, and to the configured depth.
        test::check(q.find(",0.61000))") != std::string::npos,
            "the fetched cone is wider than the one asked for");
        test::check(q.find("<=19.000") != std::string::npos,
            "and as deep as configured");
    }
    test::check_eq(list_cache(dir).size(), std::size_t(1),
        "the field was stored");

    // The same field again, and a nearby one a dither away, come from the
    // cache with nothing sent.
    const Cone_result second = catalog.cone(request());
    Cone nearby = request();
    nearby.dec_deg = 30.05;
    nearby.faintest = 18.9;
    const Cone_result third = catalog.cone(nearby);
    test::check(second.from_cache && third.from_cache, "from the cache");
    test::check_eq(service.sent.size(), std::size_t(2), "nothing more sent");
    test::check_eq(second.stars.size(), std::size_t(2), "the same 2 stars");
    test::check_eq(third.stars.size(), std::size_t(3),
        "the fainter limit brings the third");

    // With the service turned off the cache still serves.
    settings.online = false;
    Gaia_catalog offline(settings, nullptr);
    test::check(offline.cone(request()).from_cache,
        "the cache serves with no network");
    test::check_eq(offline.mpc_name(), std::string("Gaia3"),
        "the name that goes into reports");
    std::filesystem::remove_all(dir);
}

// A table shorter than the count, a service that gives up (408), fails (500) or
// cannot be reached, and an answer that is not a table are each refused with
// the reason and nothing is stored. A field of radius 0 is refused before
// anything is sent.
void
test_refusals()
{
    const std::string dir = test::temp_path("gaia_refuse");
    std::filesystem::remove_all(dir);
    Gaia_settings settings;
    settings.online = true;
    settings.cache_dir = dir;

    Fake_service cut;
    cut.table = write_catalog_csv(invented_field());
    cut.count = 9;
    Gaia_catalog short_table(settings, &cut);
    test::check(refused(short_table, "counted 9 stars in the field and "
        "returned 4"), "a table shorter than the count is refused");
    test::check(list_cache(dir).empty(), "and is not stored");

    Fake_service slow;
    slow.status = 408;
    Gaia_catalog timed_out(settings, &slow);
    test::check(refused(timed_out, "gave up on the query"),
        "a service that gives up");

    Fake_service broken;
    broken.status = 500;
    Gaia_catalog failing(settings, &broken);
    test::check(refused(failing, "HTTP 500"), "a service error");

    Fake_service unreachable;
    unreachable.status = 0;
    Gaia_catalog nowhere(settings, &unreachable);
    test::check(refused(nowhere, "could not resolve host"),
        "no network, with the reason");

    Fake_service page;
    page.count = 1;
    page.table = "<html>maintenance</html>\n";
    Gaia_catalog not_a_table(settings, &page);
    test::check(refused(not_a_table, "no column named"),
        "an answer that is not the table");
    test::check(list_cache(dir).empty(), "nothing stored by any of them");

    Fake_service unused;
    Gaia_catalog catalog(settings, &unused);
    Cone bad = request();
    bad.radius_deg = 0.0;
    bool threw = false;
    try {
        catalog.cone(bad);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw && unused.sent.empty(), "a field with no size");
    std::filesystem::remove_all(dir);
}

}  // namespace

// Runs the Gaia catalog tests against a stand-in service and a cache in
// temporary folders. Takes no arguments.
int
main()
{
    test_query();
    test_off_by_default();
    test_fetch_then_cache();
    test_refusals();
    return test::test_result();
}
