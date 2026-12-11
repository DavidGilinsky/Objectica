// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          gaia_catalog.hpp
// Purpose:       Gaia DR3 as a reference catalog: fields come from the cache
//                on disk, and, when the observer has turned it on, from a
//                Gaia query service over the network.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>

#include "http.hpp"
#include "reference_catalog.hpp"

namespace objectica {

// Where reference stars come from. This mirrors the "catalog" section of
// the observatory file.
struct Gaia_settings {
    // Ask the service for a field the cache does not hold. Off unless the
    // observer turns it on: Objectica contacts no outside service unasked.
    bool online = false;
    // A query service speaking the IVOA's Table Access Protocol, without
    // the trailing "/sync". The default is ESA's Gaia archive.
    std::string url = "https://gea.esac.esa.int/tap-server/tap";
    std::string table = "gaiadr3.gaia_source";
    std::string cache_dir;
    // A fetched field reaches this much beyond the one asked for, so the
    // other frames of a sequence, pointed a little differently, are served
    // from the cache.
    double margin_deg = 0.1;
    // A fetched field goes at least this faint, for the same reason.
    double fetch_faintest = 19.0;
    double timeout_s = 180.0;
};

// The query sent for a cone. Exposed for the tests and for `--show-query`.
std::string gaia_cone_query(const std::string &table, const Cone &field,
    bool count_only);

class Gaia_catalog : public Reference_catalog {
public:
    // `http` may be null, which is the same as `online` being false. It
    // must outlive the catalog.
    Gaia_catalog(Gaia_settings settings, Http *http);

    Cone_result cone(const Cone &request) override;

    std::string
    mpc_name() const override
    {
        return "Gaia3";
    }

private:
    std::vector<Catalog_row> fetch(const Cone &field);

    Gaia_settings settings_;
    Http *http_;
};

}  // namespace objectica
