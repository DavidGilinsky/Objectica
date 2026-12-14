// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          catalog_cache.hpp
// Purpose:       Catalog fields kept on disk, so a field fetched once is not
//                asked for again and solving can run with no network.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "reference_catalog.hpp"

namespace objectica {

// A star may have moved across the edge of a stored field between the
// catalog's epoch and the date asked for. A stored field serves a request
// only when it reaches this much beyond it: 0.01 degree is 36 arcseconds,
// which a star moving 2 arcseconds a year takes 18 years to cross. The few
// faster stars near an edge can be missed; a solver does not rest on them.
constexpr double k_motion_allowance_deg = 0.01;

// One stored field: a cone of catalog rows at the catalog's own epoch.
struct Cache_entry {
    std::string path;
    std::string catalog;        // the MPC's name for it, as "Gaia3"
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double radius_deg = 0.0;
    double faintest = 0.0;
    std::string fetched;        // UTC, when it was stored
    std::string origin;         // the service it came from
};

// Every readable entry in the folder. A file that is not an entry, or is
// damaged, is skipped. A folder that does not exist holds none.
std::vector<Cache_entry> list_cache(const std::string &dir);

// The smallest entry of that catalog that holds the whole request, if any.
std::optional<Cache_entry> find_in_cache(const std::string &dir,
    const std::string &catalog, const Cone &request);

// The rows of a stored field. Throws std::runtime_error, naming the file,
// when it cannot be read or its table is malformed.
std::vector<Catalog_row> read_cache_entry(const Cache_entry &entry);

// Store a field. The folder is made if needed, and the file appears whole
// or not at all. `entry.path` is chosen here and returned.
std::string write_cache_entry(const std::string &dir, Cache_entry entry,
    const std::vector<Catalog_row> &rows);

}  // namespace objectica
