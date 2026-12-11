// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          orbit_file.hpp
// Purpose:       The Minor Planet Center's orbit file for minor planets
//                (MPCORB.DAT, and NEA.txt and DAILY.DAT in the same
//                layout): one record's fields, the whole file read from
//                text or gzip, and a binary copy that loads quickly. The
//                layout is the MPC's page "Export Format for Minor-Planet
//                Orbits"; columns are cited at the reader. The elements
//                are rounded as published and serve to find objects, not
//                to judge measurements.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace objectica {

// One orbit: osculating elements about the Sun, referred to the ecliptic
// and equinox of J2000.0, at an epoch of 0h TT. Angles are in radians
// (the file gives degrees). The struct is written to the binary copy as
// it stands, so it holds plain values only.
struct Orbit_record {
    char packed[8];             // packed designation, ended by a 0
    double epoch_jd_tt;         // Julian date (TT) of the elements
    double mean_anomaly;        // at the epoch
    double arg_perihelion;
    double ascending_node;
    double inclination;
    double eccentricity;
    double mean_motion;         // radians per day
    double semimajor_axis_au;
    float h;                    // absolute magnitude; NaN when blank
    float g;                    // slope parameter; NaN when blank
    std::int32_t observations;  // -1 when blank
    std::int32_t last_observation;  // YYYYMMDD; 0 when absent
    std::int16_t oppositions;   // -1 when blank
    std::uint16_t flags;        // columns 162-165; 0 when absent
    char uncertainty;           // column 106: '0' to '9', E, D, F or blank
    char pad[3];

    // Bit 11 of the flags. In the files examined it is set on every
    // record with perihelion under 1.3 au and on no other.
    bool is_near_earth() const;
    // A 5-character designation is a number.
    bool is_numbered() const;
    // The low 6 bits: 1 Atira, 2 Aten, 3 Apollo, 4 Amor, and so on.
    int orbit_type() const;
};

static_assert(std::is_trivially_copyable<Orbit_record>::value,
    "Orbit_record is written to disk as it stands");
static_assert(sizeof(Orbit_record) == 96, "Orbit_record layout changed");

// Why a line was not taken as a record; empty when it was.
// Columns past 160 may be absent, so a record needs 160 characters.
bool parse_orbit_record(std::string_view line, Orbit_record &record,
    std::string &why_not);

struct Orbit_catalog {
    std::vector<Orbit_record> records;
    // The file's own opening text, up to the line of dashes; empty for a
    // file that has none. The MPC lets software keep its data provided
    // this header and an attribution go with it, so it is carried along.
    std::string header;
    long lines_skipped = 0;             // not blank and not a record
    std::vector<std::string> problems;  // the first few of those, with why
    bool from_binary_copy = false;
};

// Reads the text file, plain or gzip. Throws std::runtime_error when the
// file cannot be read or holds no record at all.
Orbit_catalog read_orbit_file(const std::string &path);

// The same through a binary copy at `copy_path`: used when it was made
// from a file of this size and modification time by this layout, and
// otherwise made anew. A copy that cannot be written is not an error.
Orbit_catalog load_orbit_catalog(const std::string &path,
    const std::string &copy_path);

// The record with this packed designation, or nullptr.
const Orbit_record *find_orbit(const Orbit_catalog &catalog,
    std::string_view packed);

}  // namespace objectica
