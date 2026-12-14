// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          gaia_catalog.cpp
// Purpose:       Gaia DR3 fields from the cache, or from a query service.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "gaia_catalog.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <stdexcept>

#include "catalog_cache.hpp"
#include "catalog_rows.hpp"

namespace objectica {

namespace {

// The present time in UTC as text, "2026-12-10T08:15:00Z".
std::string
now_utc()
{
    const std::time_t t = std::time(nullptr);
    std::tm parts;
    gmtime_r(&t, &parts);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return buf;
}

// The first lines of a service's answer, for an error message.
std::string
excerpt(const std::string &body)
{
    std::string out;
    for (char ch : body.substr(0, 300)) {
        out += (ch == '\n' || ch == '\r' || ch == '\t') ? ' ' : ch;
    }
    return out;
}

// Posts an ADQL query to the service's synchronous endpoint (`url` plus
// "/sync"), asking for CSV, and returns the body. `timeout_s` is in
// seconds. Throws std::runtime_error when nothing comes back or the status
// is not 200.
std::string
ask(Http &http, const std::string &url, const std::string &query,
    double timeout_s)
{
    const Form_fields form = {{"REQUEST", "doQuery"}, {"LANG", "ADQL"},
        {"FORMAT", "csv"}, {"QUERY", query}};
    const Http_response answer = http.post_form(url + "/sync", form,
        timeout_s);
    if (answer.status == 0) {
        throw std::runtime_error("no answer from " + url + ": " +
            answer.error);
    }
    if (answer.status == 408) {
        throw std::runtime_error(url + " gave up on the query (HTTP 408). "
            "The field may hold more stars than the service will return "
            "in one answer; ask for a brighter limit or a smaller field");
    }
    if (answer.status != 200) {
        throw std::runtime_error(url + " answered HTTP " +
            std::to_string(answer.status) + ": " + excerpt(answer.body));
    }
    return answer.body;
}

}  // namespace

// Builds the ADQL text: the catalog columns, or only a count of stars when
// `count_only`, for stars in the cone no fainter than its limit in G.
std::string
gaia_cone_query(const std::string &table, const Cone &field, bool count_only)
{
    // The "+0" keeps the service from choosing its magnitude index over
    // its sky index. Measured on ESA's archive on 2026-12-10: a 1 degree
    // cone to magnitude 19 timed out after 60 s without it and took 14 s
    // with it, returning the same stars.
    char where[400];
    std::snprintf(where, sizeof where,
        " FROM %s WHERE 1=CONTAINS(POINT('ICRS',ra,dec),"
        "CIRCLE('ICRS',%.7f,%.7f,%.5f)) AND phot_g_mean_mag+0<=%.3f",
        table.c_str(), field.ra_deg, field.dec_deg, field.radius_deg,
        field.faintest);
    if (count_only) {
        return std::string("SELECT COUNT(*) AS stars") + where;
    }
    return std::string("SELECT ") + k_gaia_columns + where;
}

// Keeps the settings and the doorway; nothing is read or asked yet.
Gaia_catalog::Gaia_catalog(Gaia_settings settings, Http *http)
    : settings_(std::move(settings)), http_(http)
{
}

// Asks the service for the count of stars in the field, then for the
// stars, and throws unless the 2 agree.
std::vector<Catalog_row>
Gaia_catalog::fetch(const Cone &field)
{
    // The count is asked first and the table checked against it: a table
    // in this format carries no mark when a service has cut it short.
    const std::string counted = ask(*http_, settings_.url,
        gaia_cone_query(settings_.table, field, true), settings_.timeout_s);
    const std::size_t line_end = counted.find('\n');
    long expected = -1;
    if (line_end != std::string::npos) {
        char *end = nullptr;
        const char *digits = counted.c_str() + line_end + 1;
        expected = std::strtol(digits, &end, 10);
        if (end == digits) {
            expected = -1;
        }
    }
    if (expected < 0) {
        throw std::runtime_error(settings_.url +
            " did not answer the count of stars: " + excerpt(counted));
    }
    const std::vector<Catalog_row> rows = parse_catalog_csv(ask(*http_,
        settings_.url, gaia_cone_query(settings_.table, field, false),
        settings_.timeout_s));
    if (static_cast<long>(rows.size()) != expected) {
        throw std::runtime_error(settings_.url + " counted " +
            std::to_string(expected) + " stars in the field and returned " +
            std::to_string(rows.size()) + "; the field is not used");
    }
    return rows;
}

// Serves the request from the cache, or fetches a wider field, stores it
// and selects the request's stars from it.
Cone_result
Gaia_catalog::cone(const Cone &request)
{
    if (!(request.radius_deg > 0.0) || request.radius_deg > 10.0 ||
        request.dec_deg < -90.0 || request.dec_deg > 90.0) {
        throw std::runtime_error("catalog: not a field Objectica asks for "
            "(radius must be above 0 and at most 10 degrees)");
    }
    Cone_result out;
    if (!settings_.cache_dir.empty()) {
        const auto held = find_in_cache(settings_.cache_dir, mpc_name(),
            request);
        if (held) {
            out.stars = select_cone(read_cache_entry(*held), request);
            out.origin = held->path;
            out.from_cache = true;
            return out;
        }
    }
    if (!settings_.online || http_ == nullptr) {
        throw std::runtime_error("the field is not in the catalog cache" +
            (settings_.cache_dir.empty() ? std::string() :
                " (" + settings_.cache_dir + ")") +
            " and asking a catalog service is turned off. Set \"online\" "
            "to true in the \"catalog\" section of the observatory file "
            "to allow it");
    }
    Cone field = request;
    field.radius_deg = request.radius_deg + settings_.margin_deg +
        k_motion_allowance_deg;
    field.faintest = std::max(request.faintest, settings_.fetch_faintest);
    const std::vector<Catalog_row> rows = fetch(field);
    out.origin = settings_.url;
    if (!settings_.cache_dir.empty()) {
        Cache_entry entry;
        entry.catalog = mpc_name();
        entry.ra_deg = field.ra_deg;
        entry.dec_deg = field.dec_deg;
        entry.radius_deg = field.radius_deg;
        entry.faintest = field.faintest;
        entry.fetched = now_utc();
        entry.origin = settings_.url;
        write_cache_entry(settings_.cache_dir, entry, rows);
    }
    out.stars = select_cone(rows, request);
    return out;
}

}  // namespace objectica
