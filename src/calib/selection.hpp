// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/selection.hpp
// Purpose:       Which calibration frames go with which sequence: the masters
//                the observer has registered, defaults per rig, selections
//                per sequence, and suggestions with reasons (requirements
//                R-109, R-112, R-113). Kept in one JSON file until the
//                database exists.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "dialect.hpp"
#include "fits_file.hpp"
#include "sequence.hpp"

namespace objectica {

// A master frame the observer has told Objectica about, with the facts its
// header gives. A fact the header does not state is empty, and matching
// says so instead of assuming.
struct Master_record {
    std::string path;
    Frame_type kind = Frame_type::Unknown;    // MasterDark, MasterFlat, ...
    long width = 0;
    long height = 0;
    std::optional<double> gain;
    std::optional<double> offset;
    std::optional<double> binning;
    std::optional<double> exposure_s;
    std::optional<double> temp_c;
    std::optional<std::string> filter;
    std::optional<std::string> instrument;
    std::optional<Utc_time> taken;    // DATE-OBS of the master
};

Master_record describe_master(const std::string &path, const Header &header,
    long width, long height, const Dialect_table &table);

// What to do for one kind of master when a sequence has no selection.
//   ""       nothing set
//   "match"  use the best registered master that fits
//   "none"   use no master of this kind
//   a path   use that master
struct Rig_default {
    std::string dark;
    std::string flat;
    std::string bias;
    // What becomes of a sequence that ends with no calibration at all.
    // False holds it for a person, which is the default.
    bool process_uncalibrated = false;
};

// The observer's choice for one sequence. An empty path means no master of
// that kind is to be used.
struct Selection {
    Sequence_key key;
    std::string dark;
    std::string flat;
    std::string bias;
    std::string chosen_by;    // "observer", "accepted suggestion", ...
    std::string chosen_at;    // UTC, "2026-12-10T19:04:11"
    std::string note;
};

struct Calibration_store {
    std::vector<Master_record> masters;
    std::map<std::string, Rig_default> rig_defaults;
    std::vector<Selection> selections;

    // Adds the master, replacing a record with the same path.
    void add_master(const Master_record &record);
    bool remove_master(const std::string &path);
    const Master_record *find_master(const std::string &path) const;
    // Stores the selection, replacing one with the same key.
    void set_selection(const Selection &selection);
    const Selection *find_selection(const Sequence_key &key) const;
};

// Throws std::runtime_error describing what is wrong.
Calibration_store parse_calibration_store(const std::string &json_text);
std::string format_calibration_store(const Calibration_store &store);
// A missing file loads as an empty store; saving creates the folder.
Calibration_store load_calibration_store(const std::string &path);
void save_calibration_store(const std::string &path,
    const Calibration_store &store);

// A registered master that could serve a sequence, with why.
struct Suggestion {
    const Master_record *master = nullptr;
    // Lower is better. Counts sensor temperature difference and days
    // between the master and the sequence; see suggest().
    double score = 0.0;
    std::vector<std::string> reasons;
};

// Masters of `kind` (MasterDark, MasterFlat or MasterBias) that fit the
// sequence, best first. A master is left out if its size or binning
// differs, or if a fact both sides state disagrees where it must agree:
// gain and offset for darks and biases, exposure for darks (no dark is
// scaled to another exposure), filter for flats. A fact the master does not
// state does not exclude it, but is listed among the reasons as unverified
// and costs it in the ranking. Among those that fit, a smaller temperature
// difference (darks) and fewer days from the sequence rank higher.
std::vector<Suggestion> suggest(Frame_type kind, const Sequence &sequence,
    const Calibration_store &store);

struct Resolved_calibration {
    enum class Status {
        Selected,       // the observer chose for this sequence
        RigDefault,     // the rig's defaults gave at least one master
        Uncalibrated,   // nothing applies; the rig says to go on regardless
        Held            // nothing applies; wait for a person
    };

    Status status = Status::Held;
    std::string dark;    // empty: none
    std::string flat;
    std::string bias;
    std::string chosen_by;
    std::vector<std::string> notes;    // how each master was arrived at
};

// The calibration to use for a sequence: its own selection if there is one,
// otherwise the rig's defaults, otherwise held or uncalibrated as the rig
// says. Nothing is applied that the observer did not choose, directly or
// through a default they set.
Resolved_calibration resolve_calibration(const Sequence &sequence,
    const Calibration_store &store);

const char *calibration_status_name(Resolved_calibration::Status status);

}  // namespace objectica
