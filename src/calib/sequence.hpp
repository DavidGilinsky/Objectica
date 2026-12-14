// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/sequence.hpp
// Purpose:       Grouping frames into sequences (frame sets): the frames of
//                one field, taken with one rig on one night with one set of
//                camera settings. A sequence is what calibration frames are
//                chosen for (requirements R-107, R-109).
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <string>
#include <vector>

#include "dialect.hpp"
#include "observatory.hpp"

namespace objectica {

// One light frame with everything decided about it.
struct Sequence_frame {
    std::string path;
    Frame_meta meta;
    long width = 0;
    long height = 0;
    Rig_identity rig;
    Site_result site;
    Frame_timing timing;
    std::string field;    // see field_label()
    std::string night;    // "2026-11-03"; empty if it cannot be worked out
    std::string filter;   // "-" when the frame names none
};

// What makes 2 frames members of the same sequence. Camera settings are part
// of it because calibration frames must match them.
struct Sequence_key {
    std::string rig;
    std::string night;
    std::string field;
    std::string filter;
    long width = 0;
    long height = 0;
    double exposure_s = 0.0;
    double gain = -1.0;      // -1 when the header gives none
    double offset = -1.0;
    double binning = 1.0;

    // Orders keys by rig, night, field and filter, then width, height,
    // exposure, gain, offset and binning.
    bool operator<(const Sequence_key &other) const;
    // True when every member is equal; the numbers are compared exactly.
    bool operator==(const Sequence_key &other) const;
};

struct Sequence {
    Sequence_key key;
    std::vector<Sequence_frame> frames;    // in order of mid-exposure time
    int timing_suspect = 0;                // frames whose timing is suspect
    int without_time = 0;                  // frames with no usable time
    // Distinct warnings across the frames, each with how many frames gave
    // it, so 300 frames with one problem read as one line.
    std::vector<std::pair<std::string, int>> warnings;
};

// The label of the field a frame shows. The archive's object folder when
// there is one, since the filing tool has already made names uniform;
// otherwise the header's object name with spaces removed and letters
// upper-cased; otherwise the pointing rounded to a tenth of a degree, as
// "RA123.4+56.7"; otherwise "unknown".
std::string field_label(const Frame_meta &meta, const Path_facts &path_facts);

// The observing night a frame belongs to, as the local date on which that
// night began. Local time is taken from the longitude alone (15 degrees per
// hour), and the day changes at local noon, so frames either side of
// midnight share a night. A frame whose time is unknown is not passed
// here; describe_frame leaves its night empty.
std::string night_of(Utc_time mid_exposure, double longitude_deg);

// Fills in everything about one frame from its header and path.
Sequence_frame describe_frame(const std::string &path, const Header &header,
    long width, long height, const Dialect_table &table,
    const Observatory &obs);

// Groups frames into sequences, ordered by rig, night, field, filter and
// settings. Frames that are not lights are left out and counted in
// `skipped`.
std::vector<Sequence> build_sequences(std::vector<Sequence_frame> frames,
    int &skipped);

}  // namespace objectica
