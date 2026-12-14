// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/data/mpc_api.hpp
// Purpose:       Orbits from the Minor Planet Center's API: reading its
//                answer, asking for 1 object, and keeping what came back.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Source: the MPC's Orbits API page (saved as evidence/mpc/docs__mpc-ops-
// docs_apis_get-orb.html): "https://data.minorplanetcenter.net/api/get-orb",
// "Method: GET", the designation passed as JSON, "limited to single object
// queries". The MPC asks for "not more than 5 requests per second"; this
// client leaves half a second between requests. 5 answers fetched on
// 2026-12-12 are saved under evidence/m3/mpcapi/.
//
// Why: the orbit file prints elements to 7 decimals. The API gives the
// same orbit, at the same epoch, with every digit, and its uncertainties.
// Observed on (433): the file's elements are the API's rounded, and the
// API's Cartesian state equals its own Keplerian elements to 1e-15 au
// taken as heliocentric, ecliptic of J2000, with the Gaussian constant.
//
// What is read: the Keplerian set "KEP" (a in au; e; i, node, argument of
// perihelion and mean anomaly in degrees), the epoch (a modified Julian
// date in TT, which the answer calls TDT), H and G, the uncertainty
// parameter U, and the 1-sigma uncertainties of the Cartesian position.
// An answer is refused unless its reference system is "Ecliptic", its
// time system TDT or TT, and its designation the one asked for.
//
// Not read: the covariance, the cometary set, and non-gravitational
// terms; an orbit that says it has such terms is refused, since the
// integration here does not apply them.
#pragma once

#include <optional>
#include <string>

#include "http.hpp"
#include "two_body.hpp"

namespace objectica {

struct Mpc_orbit {
    std::string packed;         // the MPC's packed designation
    Elements elements;          // angles in radians, as the orbit file's
    double h = 0.0;             // NaN when absent
    double g = 0.0;
    int u = -1;                 // uncertainty parameter; -1 when absent
    // Root sum of squares of the 3 position uncertainties at the epoch, au.
    double sigma_position_au = 0.0;
    std::string fitted;         // when the MPC fitted it
};

// Reads the API's whole answer. Throws std::runtime_error saying why an
// answer holds no usable orbit.
Mpc_orbit parse_mpc_orbit(const std::string &response_text);

struct Mpc_orbit_settings {
    // May the API be asked? False unless the observer set it.
    bool online = false;
    std::string url;            // the API's root; empty for the MPC's
    std::string dir;            // where answers are kept
    double max_age_days = 30.0;
    double pause_s = 0.5;       // left between 2 requests
    double timeout_s = 60.0;
};

// Orbits by packed designation, from the folder of kept answers and, when
// allowed, from the API.
class Mpc_orbits {
public:
    // `http` is kept by reference and must outlive this object.
    Mpc_orbits(Http &http, Mpc_orbit_settings settings);

    // The orbit, or none. A kept answer younger than max_age_days is used
    // as it is. An older one, or none, is asked for again when online; if
    // that fails or is not allowed, the old answer is used and `note` says
    // how old it is. `note` is empty when all went as wanted.
    std::optional<Mpc_orbit> get(const std::string &packed,
        std::string &note);

    // Orbits the API gave that read as the one asked for.
    long fetched() const { return fetched_; }
    // Orbits taken from the kept answers, old ones included.
    long from_cache() const { return from_cache_; }
    // Requests to the API that gave no orbit of the object asked for.
    long failed() const { return failed_; }

private:
    Http &http_;
    Mpc_orbit_settings settings_;
    long fetched_ = 0;
    long from_cache_ = 0;
    long failed_ = 0;
    double last_request_ = 0.0;     // seconds on the steady clock
};

}  // namespace objectica
