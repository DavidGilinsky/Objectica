// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          reference_catalog.hpp
// Purpose:       Reference stars for a field: what a catalog star is, how its
//                position is carried to the date of a frame, and the one
//                interface every catalog source is reached through.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace objectica {

// Marks on a reference star. A star with any of them is still returned;
// the solver and the photometry decide what to leave out.
constexpr std::uint16_t k_ref_no_proper_motion = 1;  // position not moved
constexpr std::uint16_t k_ref_no_color = 2;          // BP or RP missing
constexpr std::uint16_t k_ref_duplicated = 4;        // catalog's own mark
constexpr std::uint16_t k_ref_poor_fit = 8;          // RUWE above the limit
constexpr std::uint16_t k_ref_no_magnitude = 16;     // G missing

// RUWE is Gaia's measure of how well a single star's motion fits its
// observations; values well above 1 suggest a double star or a disturbed
// measurement. 1.4 is the limit commonly used (general knowledge, not tied
// to a saved source).
constexpr double k_ruwe_limit = 1.4;

// A star as the catalog holds it, at the catalog's own epoch. Not-a-number
// marks a value the catalog does not give.
struct Catalog_row {
    std::int64_t source_id = 0;
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double ra_error_mas = 0.0;      // along right ascension, on the sky
    double dec_error_mas = 0.0;
    double pm_ra_mas_yr = 0.0;      // on the sky: includes cos(dec)
    double pm_dec_mas_yr = 0.0;
    double pm_ra_error = 0.0;
    double pm_dec_error = 0.0;
    double epoch_year = 2016.0;     // Julian year
    double g_mag = 0.0;
    double bp_mag = 0.0;
    double rp_mag = 0.0;
    double ruwe = 0.0;
    bool duplicated = false;
};

// A star at the date of a frame.
struct Reference_star {
    std::int64_t source_id = 0;
    double ra_deg = 0.0;            // ICRS, at the date asked for
    double dec_deg = 0.0;
    // Uncertainty of that position at that date, in thousandths of an
    // arcsecond on the sky: the catalog's position uncertainty and its
    // proper motion uncertainty times the years elapsed, added in
    // quadrature. The catalog's correlations between the two are not used.
    double sigma_ra_mas = 0.0;
    double sigma_dec_mas = 0.0;
    double pm_ra_mas_yr = 0.0;      // 0 when the catalog gives none
    double pm_dec_mas_yr = 0.0;
    double g_mag = 0.0;             // not-a-number when missing
    double bp_mag = 0.0;
    double rp_mag = 0.0;
    std::uint16_t flags = 0;
};

// What is asked of a catalog: every star within `radius_deg` of the center
// and no fainter than `faintest` in G, at the date `epoch_year`.
struct Cone {
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double radius_deg = 0.0;
    double faintest = 0.0;
    double epoch_year = 2016.0;
};

struct Cone_result {
    std::vector<Reference_star> stars;      // brightest first
    // Where the stars came from, in words for a person: the service asked,
    // or the cache file read.
    std::string origin;
    bool from_cache = false;
};

// The interface. `cone` throws std::runtime_error saying what went wrong;
// it never returns a partial field as if it were whole.
class Reference_catalog {
public:
    virtual ~Reference_catalog() = default;
    // Every star of the request's cone at its date, brightest first.
    // Throws std::runtime_error when the whole field cannot be given.
    virtual Cone_result cone(const Cone &request) = 0;
    // The name the Minor Planet Center lists for this catalog, which goes
    // into every report made with it.
    virtual std::string mpc_name() const = 0;
};

// Angle between two directions, in degrees. Exact for small and large
// separations alike.
double angular_separation_deg(double ra1_deg, double dec1_deg,
    double ra2_deg, double dec2_deg);

// Julian year of a Julian date, the scale catalog epochs are given in.
double julian_year(double jd);

// Carry a star from the catalog's epoch to `epoch_year`. Proper motion is
// applied along a great circle, so it holds near the poles. Parallax and
// radial velocity are not applied.
Reference_star propagate(const Catalog_row &row, double epoch_year);

// Rows inside the cone, carried to its date, brightest first. A row with no
// G magnitude cannot be shown to meet the limit and is dropped.
std::vector<Reference_star> select_cone(const std::vector<Catalog_row> &rows,
    const Cone &request);

}  // namespace objectica
