// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          grappa_catalog.hpp
// Purpose:       Reference stars from GRAPPA3E, a copy of Gaia EDR3 kept on
//                disk as 1 file for each square degree of sky, so a field
//                is served with no network: the record format, the files a
//                field needs, and the 10 archives the catalog comes in.
// Created:       2026-12-11
// Last Modified: 2026-12-19
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

#include "reference_catalog.hpp"

namespace objectica {

// A record is 52 bytes, least significant byte first, with no padding.
constexpr int k_grappa_record = 52;

// 1 record as a catalog row. Values the record marks as absent are
// not-a-number: the proper motion and RUWE of a star with a position
// only, and a magnitude that was not measured. All at epoch 2016.0.
Catalog_row decode_grappa_record(const unsigned char *bytes);

// 1 of the catalog's files. `dec_dir` is the directory's number, the
// declination of the zone's southern edge plus 90: 5 to 174. Under 5 and
// over 174 are the 2 polar caps, each 1 file for all right ascensions.
struct Grappa_zone {
    int dec_dir = 0;
    int ra_cell = 0;            // 0 to 359; not used for a polar cap
};

// Where that file is under the catalog's folder.
std::string grappa_zone_path(const std::string &dir, const Grappa_zone &zone);

// The files that hold every star within the cone.
std::vector<Grappa_zone> grappa_zones(double ra_deg, double dec_deg,
    double radius_deg);

// 1 of the 10 archives the catalog is downloaded in.
struct Grappa_band {
    std::string file;           // as named on the server
    int first_dir = 0;          // directories it unpacks to, inclusive
    int last_dir = 0;
    bool south_cap = false;     // holds S85-90
    bool north_cap = false;     // holds N85-90
    double dec_low = 0.0;       // the declinations it covers
    double dec_high = 0.0;
};

// The 10 archives, from the south pole to the north.
const std::vector<Grappa_band> &grappa_bands();

// The archive that holds a zone's file.
const Grappa_band &grappa_band_of(const Grappa_zone &zone);

// How many of an archive's directories (and polar file) are under `dir`.
struct Grappa_band_state {
    int present = 0;
    int expected = 0;
};

// Counts the archive's directories, and its polar file if it has one,
// that exist under `dir`. Only their presence is checked, not their
// contents.
Grappa_band_state grappa_band_state(const std::string &dir,
    const Grappa_band &band);

// The archives a field's stars come from that are not on disk under dir:
// the file name of each archive holding a zone file the cone needs and
// that is missing, each once, southernmost first. Empty when every file
// the cone needs is there. All angles in degrees. Nothing is opened; an
// empty or absent dir gives every archive the cone touches.
std::vector<std::string> grappa_missing_archives(const std::string &dir,
    double ra_deg, double dec_deg, double radius_deg);

// Where the archives are published.
extern const char *const k_grappa_url;

struct Grappa_settings {
    std::string dir;            // the folder the archives were unpacked in
};

class Grappa_catalog : public Reference_catalog {
public:
    // Keeps the settings; no file is opened until `cone` is called.
    explicit Grappa_catalog(Grappa_settings settings);

    // Throws std::runtime_error when a file the field needs is not there,
    // naming the file and the archive it comes in: a field is never
    // served from part of the sky it covers.
    Cone_result cone(const Cone &request) override;

    // GRAPPA3E holds the early third release, which the MPC names apart
    // from the full one.
    std::string
    mpc_name() const override
    {
        return "Gaia3E";
    }

private:
    Grappa_settings settings_;
};

}  // namespace objectica
