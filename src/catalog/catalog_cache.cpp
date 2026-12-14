// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          catalog_cache.cpp
// Purpose:       The catalog cache: one text file per stored field, a few
//                lines saying which field it is, then the rows.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "catalog_cache.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "catalog_rows.hpp"

namespace objectica {

namespace {

const char *const k_magic = "# objectica catalog field 1";

// Reads the lines at the top of a cache file into `entry`. Returns false
// when the file cannot be opened, does not begin with the marker line, or
// lacks any of catalog, ra, dec, radius and faintest (or a radius above 0).
bool
read_header(const std::string &path, Cache_entry &entry)
{
    std::ifstream in(path);
    std::string line;
    if (!in || !std::getline(in, line) || line != k_magic) {
        return false;
    }
    entry = Cache_entry();
    entry.path = path;
    int found = 0;
    while (std::getline(in, line) && !line.empty() && line[0] == '#') {
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos || eq < 3) {
            continue;
        }
        const std::string key = line.substr(2, eq - 2);
        const std::string value = line.substr(eq + 1);
        if (key == "catalog") {
            entry.catalog = value;
            ++found;
        } else if (key == "ra") {
            entry.ra_deg = std::atof(value.c_str());
            ++found;
        } else if (key == "dec") {
            entry.dec_deg = std::atof(value.c_str());
            ++found;
        } else if (key == "radius") {
            entry.radius_deg = std::atof(value.c_str());
            ++found;
        } else if (key == "faintest") {
            entry.faintest = std::atof(value.c_str());
            ++found;
        } else if (key == "fetched") {
            entry.fetched = value;
        } else if (key == "origin") {
            entry.origin = value;
        }
    }
    return found == 5 && entry.radius_deg > 0.0;
}

}  // namespace

// Lists the folder's .csv files whose header reads as a stored field.
std::vector<Cache_entry>
list_cache(const std::string &dir)
{
    std::vector<Cache_entry> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end;
        !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".csv") {
            continue;
        }
        Cache_entry entry;
        if (read_header(it->path().string(), entry)) {
            out.push_back(entry);
        }
    }
    return out;
}

// The smallest stored field of `catalog` that goes as faint as the request
// and holds its cone with k_motion_allowance_deg to spare; none if no entry
// does.
std::optional<Cache_entry>
find_in_cache(const std::string &dir, const std::string &catalog,
    const Cone &request)
{
    std::optional<Cache_entry> best;
    for (const Cache_entry &entry : list_cache(dir)) {
        if (entry.catalog != catalog || entry.faintest < request.faintest) {
            continue;
        }
        const double apart = angular_separation_deg(entry.ra_deg,
            entry.dec_deg, request.ra_deg, request.dec_deg);
        if (apart + request.radius_deg + k_motion_allowance_deg >
            entry.radius_deg) {
            continue;
        }
        if (!best || entry.radius_deg < best->radius_deg) {
            best = entry;
        }
    }
    return best;
}

// Reads and parses an entry's file; errors are rethrown with its path.
std::vector<Catalog_row>
read_cache_entry(const Cache_entry &entry)
{
    std::ifstream in(entry.path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + entry.path);
    }
    std::ostringstream text;
    text << in.rdbuf();
    try {
        return parse_catalog_csv(text.str());
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(entry.path + ": " + e.what());
    }
}

// Writes the header lines and the rows to a temporary file beside the
// final one, then renames it. Throws std::runtime_error when the folder
// cannot be made or the file cannot be written.
std::string
write_cache_entry(const std::string &dir, Cache_entry entry,
    const std::vector<Catalog_row> &rows)
{
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        throw std::runtime_error("cannot make " + dir + ": " + ec.message());
    }
    char name[160];
    std::snprintf(name, sizeof name, "%s_%09.5f_%+09.5f_r%.4f_g%.2f.csv",
        entry.catalog.c_str(), entry.ra_deg, entry.dec_deg, entry.radius_deg,
        entry.faintest);
    entry.path = (std::filesystem::path(dir) / name).string();
    const std::string partial =
        entry.path + ".part" + std::to_string(static_cast<long>(getpid()));
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        char numbers[200];
        std::snprintf(numbers, sizeof numbers,
            "# ra=%.9f\n# dec=%.9f\n# radius=%.9f\n# faintest=%.4f\n",
            entry.ra_deg, entry.dec_deg, entry.radius_deg, entry.faintest);
        out << k_magic << '\n'
            << "# catalog=" << entry.catalog << '\n'
            << numbers
            << "# fetched=" << entry.fetched << '\n'
            << "# origin=" << entry.origin << '\n'
            << write_catalog_csv(rows);
        out.flush();
        if (!out) {
            std::filesystem::remove(partial, ec);
            throw std::runtime_error("cannot write " + partial);
        }
    }
    std::filesystem::rename(partial, entry.path, ec);
    if (ec) {
        std::filesystem::remove(partial, ec);
        throw std::runtime_error("cannot write " + entry.path);
    }
    return entry.path;
}

}  // namespace objectica
