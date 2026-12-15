// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/night_store.hpp
// Purpose:       A night's results in the database: the sequence, its
//                frames, each frame's plate solution in summary, and the
//                known objects measured in them.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The pixels and the long tables stay files. What is recorded here is read
// from 2 kinds of file the pipeline already writes: the table `solve -o`
// makes for a frame (its header carries the frame's own header, the plate
// solution and the brightness scale), and the KNOWN table `known --measure
// -o` makes for a night. Each is named in the database by path and
// SHA-256, so a file changed afterward is noticed.
//
// Recording a night again replaces what was recorded for it: 1 sequence
// has 1 set of rows. It is done in 1 transaction, so a failure leaves the
// earlier record as it was.
//
// Units are those of the files: degrees on the sky, arcseconds for
// residuals and uncertainties, pixels on the detector, seconds, magnitudes.
#pragma once

#include <limits>
#include <map>
#include <string>
#include <vector>

#include "database.hpp"
#include "fits_file.hpp"

namespace objectica {

// What a number is when its source does not give it.
constexpr double k_not_a_number = std::numeric_limits<double>::quiet_NaN();

// A frame's plate solution in summary, as its table's header states it.
// Every number is not-a-number when the header does not give it.
struct Solution_summary {
    bool solved = false;        // the header holds a plate solution
    double ra_deg = k_not_a_number;              // of the reference pixel
    double dec_deg = k_not_a_number;
    double scale_arcsec = k_not_a_number;        // per pixel
    double rotation_deg = k_not_a_number;        // y axis, from north through east
    double rms_ra_arcsec = k_not_a_number;       // scatter of the stars fitted
    double rms_dec_arcsec = k_not_a_number;
    double distortion_order = k_not_a_number;    // 1 is none
    double sources = k_not_a_number;             // in the table
    double stars_matched = k_not_a_number;       // sources on a catalog star
    double stars_fitted = k_not_a_number;
    double fwhm_px = k_not_a_number;             // median star width
    std::string catalog;        // the MPC's name for the star catalog
    double zero_point = k_not_a_number;
    double limiting_mag = k_not_a_number;
    double position_factor = k_not_a_number;     // claimed uncertainties multiplied by this
    double position_floor_arcsec = k_not_a_number;   // and this added in quadrature
    bool calibrated = false;    // the frame had masters applied by Objectica
};

// Reads the summary from a solved table's primary header.
Solution_summary solution_from_header(const Header &header);

// One frame of the night.
struct Night_frame {
    std::string name;           // the frame's file name
    std::string path;           // empty when the frame itself was not found
    long long size_bytes = -1;  // of the frame; -1 when not found
    std::string modified_at;    // of the frame, UTC "YYYY-MM-DD HH:MM:SS"
    std::string mid_utc;        // mid-exposure, as the time rule gave it
    double exposure_s = k_not_a_number;
    std::string time_rule;
    bool timing_suspect = false;
    // Its table: empty path when the frame was not solved, with the
    // reason. The name the KNOWN table knows it by is the table's file
    // name.
    std::string table_name;
    std::string table_path;
    std::string table_sha256;
    std::string reason;
    Solution_summary solution;
};

// One row of the KNOWN table: text columns and numeric columns by their
// lower-case names. A number that is not-a-number is recorded as NULL.
struct Known_row {
    std::map<std::string, std::string> text;
    std::map<std::string, double> number;
};

// The names of the KNOWN table's text columns that are recorded, lower
// case.
const std::vector<std::string> &known_text_columns();
// The same for its numeric columns.
const std::vector<std::string> &known_number_columns();

// Reads every row of a KNOWN table. Throws std::runtime_error naming the
// first column that is missing, as a table written by an older Objectica
// would lack some.
std::vector<Known_row> known_rows(const Fits_table &table);

// A night to record.
struct Night {
    std::string label;          // unique: field, night, filter and rig
    std::string field;
    std::string rig;
    std::string night;          // "2026-04-07", the local date it began
    std::string filter;
    double exposure_s = k_not_a_number;
    std::vector<Night_frame> frames;
    // The KNOWN table, when known objects were measured; else empty.
    std::string known_path;
    std::string known_sha256;
    std::vector<Known_row> known;
    // The night's summary from the KNOWN table's header; not-a-number when
    // there is none.
    double scatter_ratio = k_not_a_number;       // scatter over claimed uncertainty
    double clock_s = k_not_a_number;             // to add to the frames' times
    double clock_sigma_s = k_not_a_number;
    std::string program;        // "objectica 0.3.0"
};

// "field_night_filter_rig", with anything but letters, digits, '-', '+'
// and '.' turned to '_'.
std::string night_label(const std::string &field, const std::string &night,
    const std::string &filter, const std::string &rig);

// The 1 label every frame of a night shares. Throws std::runtime_error,
// listing each label with its count, when the labels are not all the same:
// a night to record is 1 sequence. Empty input gives an empty label.
std::string one_sequence(const std::vector<std::string> &labels);

// What recording did.
struct Night_recorded {
    long long frame_set_id = 0;
    bool replaced = false;      // the night was on record already
    int frames = 0;
    int solved = 0;
    int positions = 0;          // rows of known objects
    int tracks = 0;             // objects
};

// Records the night, replacing any earlier record of the same label, in 1
// transaction. Throws Db_error and leaves the database as it was when
// anything fails, and std::invalid_argument for a night with no label or
// no frame. Decisions a person made about the earlier record's objects
// belong to its measurements and would go with it: unless
// `discard_reviews` is true, a night with any is refused with
// std::runtime_error saying how many. The same holds for a night a report
// was built from: the report stays, but its positions would no longer lead
// back to the rows they came from.
Night_recorded record_night(Database &db, const Night &night,
    bool discard_reviews = false);

// A recorded night, for a list.
struct Night_listed {
    long long id = 0;
    std::string label;
    std::string night;
    std::string field;
    std::string rig;
    std::string filter;
    int frames = 0;
    int solved = 0;
    int objects = 0;            // -1 when known objects were not measured
    int positions = 0;
    double scatter_ratio = k_not_a_number;       // not-a-number when there is none
    std::string recorded_at;
};

// Every recorded night, newest night first.
std::vector<Night_listed> list_nights(Database &db);

// Removes a night's record, with its frames, solutions, known objects and
// tracks. The files are not touched. Returns false when no night has that
// label.
bool forget_night(Database &db, const std::string &label);

// A recorded file that is no longer what was recorded.
struct File_problem {
    std::string night;          // the night's label
    std::string kind;           // "table", "KNOWN table" or "frame"
    std::string path;
    std::string problem;        // "missing", "changed", "no checksum"...
};

// What a check of the recorded files found.
struct Files_checked {
    int tables = 0;             // solved tables looked at
    int known = 0;              // KNOWN tables looked at
    int frames = 0;             // frames looked at
    std::vector<File_problem> problems;
};

// Compares every recorded file with the file on disk: a solved table and a
// KNOWN table by SHA-256, a frame by its size. A file that is gone, a
// table recorded with no checksum, and a file that differs are each
// reported. Changes nothing.
Files_checked check_recorded_files(Database &db);

}  // namespace objectica
