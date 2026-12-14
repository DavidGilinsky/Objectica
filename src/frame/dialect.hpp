// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/dialect.hpp
// Purpose:       Turning a header into the facts the pipeline needs, through
//                a table that says which keywords each capture program uses
//                (requirement R-103). The table is data, loaded at run time.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "fits_file.hpp"
#include "utc_time.hpp"

namespace objectica {

// One place a field may be read from.
struct Key_ref {
    std::string keyword;
    // For a longitude only: this keyword counts west as positive, so the
    // value is negated to reach the east-positive convention used throughout.
    bool west_positive = false;
};

struct Dialect {
    std::string name;
    // The dialect applies if any listed keyword's value starts with its
    // prefix.
    std::vector<std::pair<std::string, std::string>> match;
    // Per-dialect replacements for entries of the default tables.
    std::map<std::string, std::vector<Key_ref>> fields;
    std::map<std::string, std::string> frame_types;
};

struct Dialect_table {
    std::map<std::string, std::vector<Key_ref>> default_fields;
    std::map<std::string, std::string> default_frame_types;
    std::vector<Dialect> dialects;
};

// Throws std::runtime_error describing what is wrong with the text or file.
Dialect_table parse_dialect_table(const std::string &json_text);
// Reads the table from the file at `path`. Throws std::runtime_error naming
// the path if the file cannot be opened or parse_dialect_table refuses it.
Dialect_table load_dialect_table(const std::string &path);

enum class Frame_type {
    Unknown,
    Light,
    Dark,
    Flat,
    Bias,
    FlatDark,
    MasterDark,
    MasterFlat,
    MasterBias
};

// The type as a lower-case name, as "master_dark"; "unknown" for Unknown.
const char *frame_type_name(Frame_type type);

// What a header says, in one vocabulary and one set of units. A field the
// header does not give is empty; nothing is guessed.
struct Frame_meta {
    std::string dialect;                    // "unknown" if none matched
    Frame_type frame_type = Frame_type::Unknown;
    std::optional<double> exposure_s;
    std::optional<Utc_time> date_obs;       // as written, start of exposure
    std::optional<Utc_time> date_avg;       // the program's own midpoint
    std::optional<std::string> instrument;
    std::optional<std::string> telescope;
    std::optional<std::string> object;
    std::optional<std::string> filter;
    std::optional<double> gain;             // the camera's gain setting
    // Electrons per camera unit, which sets how noisy a star's own light
    // is. Not the gain setting above.
    std::optional<double> electrons_per_adu;
    std::optional<double> offset;
    std::optional<double> ccd_temp_c;
    std::optional<double> focal_length_mm;
    std::optional<double> pixel_size_um;    // unbinned
    std::optional<double> binning;
    std::optional<double> ra_deg;           // approximate pointing, J2000
    std::optional<double> dec_deg;
    std::optional<double> site_lat_deg;     // north positive
    std::optional<double> site_long_deg;    // east positive
    std::optional<double> site_elev_m;
    std::optional<std::string> bayer_pattern;
    int bayer_x_offset = 0;
    int bayer_y_offset = 0;
    bool bottom_up = false;                 // from ROWORDER
    std::optional<std::string> pier_side;
    bool has_wcs = false;                   // CTYPE1 and CRVAL1 present

    // Field name to the keyword it was read from, for provenance.
    std::map<std::string, std::string> sources;
    // Things a person should look at: values present but unreadable, and
    // keywords for one field that disagree.
    std::vector<std::string> warnings;
};

// Resolves a header into Frame_meta. The dialect is the first whose match rule
// the header meets; with none, the default tables serve alone. Each field is
// read from the first of its keywords that is present. A value that cannot be
// read leaves the field empty and adds a warning.
Frame_meta resolve_frame_meta(const Header &header,
    const Dialect_table &table);

// Image scale in arcseconds per pixel from focal length, pixel size and
// binning. Nothing if any of the 3 is missing.
std::optional<double> pixel_scale_arcsec(const Frame_meta &meta);

}  // namespace objectica
