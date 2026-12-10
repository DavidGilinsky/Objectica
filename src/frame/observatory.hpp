// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/observatory.hpp
// Purpose:       The observer's own facts: sites and rigs, with each rig's
//                rule for mid-exposure time. Read from a file the observer
//                keeps; nothing here is built in (requirements R-104, R-105,
//                R-108, R-813).
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "dialect.hpp"
#include "utc_time.hpp"

namespace objectica {

struct Site {
    std::string name;
    double latitude_deg = 0.0;     // north positive
    double longitude_deg = 0.0;    // east positive
    double elevation_m = 0.0;      // above mean sea level
    // A header position within this many degrees of the site, in both
    // coordinates, counts as the site.
    double match_tolerance_deg = 0.05;
};

// Where the mid-exposure time comes from.
enum class Time_source {
    StartPlusHalf,     // DATE-OBS plus half the exposure
    ProgramMidpoint    // the capture program's own midpoint (DATE-AVG)
};

// How the clock that stamps the frames is kept. Recorded with each
// measurement; it changes no arithmetic.
enum class Clock_kind { Unknown, Network, Gps, GpsPps };

struct Time_rule {
    Time_source source = Time_source::StartPlusHalf;
    // Added to the result: a measured latency of the camera, if known.
    double delay_s = 0.0;
    Clock_kind clock = Clock_kind::Unknown;
    // For the report: the random and the systematic time uncertainty.
    std::optional<double> random_uncertainty_s;
    std::optional<double> systematic_uncertainty_s;
    // The usual value of (program midpoint) minus (start plus half the
    // exposure) for this rig, and how far a frame may depart from it before
    // its timing is suspect. Unset means the check is not made.
    std::optional<double> usual_midpoint_gap_s;
    double midpoint_gap_tolerance_s = 0.2;
};

struct Rig {
    std::string name;
    std::string site;    // name of a Site; empty for a rig that travels
    // A frame belongs to the rig when every condition that is set holds.
    std::vector<std::string> instrument_any;    // substrings of INSTRUME
    std::vector<std::string> telescope_any;     // substrings of TELESCOP
    std::optional<long> width;
    std::optional<long> height;
    std::optional<double> focal_min_mm;
    std::optional<double> focal_max_mm;
    Time_rule time;
};

struct Observatory {
    std::vector<Site> sites;
    std::vector<Rig> rigs;
    // Optional. Folders holding PixInsight WBPP work. Their logs say which
    // masters that script used for which light frames; Objectica reads them
    // only when asked to reuse or import those choices.
    std::vector<std::string> wbpp_log_dirs;
};

// Throws std::runtime_error saying what is wrong, including a rig that names
// a site which is not defined.
Observatory parse_observatory(const std::string &json_text);
Observatory load_observatory(const std::string &path);

const Site *find_site(const Observatory &obs, const std::string &name);

// The first rig whose conditions the frame meets, or null. A rig with no
// conditions set matches nothing, so an empty entry cannot claim every frame.
const Rig *match_rig(const Observatory &obs, const Frame_meta &meta,
    long width, long height);

struct Frame_timing {
    // Empty when the header lacks what the rule needs.
    std::optional<Utc_time> mid_exposure;
    std::string rule;    // what was done, in words, for the record
    // (program midpoint) minus (start plus half the exposure), when the
    // header offers both.
    std::optional<double> midpoint_gap_s;
    // True when the time should not go into a report without a person
    // looking: see `reasons`.
    bool suspect = false;
    std::vector<std::string> reasons;
};

// `rig` may be null: the time is then start plus half the exposure and is
// marked suspect, because no rule has been stated for the frame.
Frame_timing resolve_timing(const Frame_meta &meta, const Rig *rig);

struct Site_result {
    const Site *site = nullptr;    // null when the frame's site is not known
    std::vector<std::string> notes;       // how the site was arrived at
    std::vector<std::string> warnings;    // disagreements to look at
};

// The site a frame was taken at. The header's position, when it has one, is
// compared with the rig's site: a match confirms it, a mismatch is reported
// and leaves the site unknown, since the rig may have been taken elsewhere.
// A header with no position takes the rig's site on trust and says so.
Site_result resolve_site(const Frame_meta &meta, const Observatory &obs,
    const Rig *rig);

const char *clock_kind_name(Clock_kind kind);

}  // namespace objectica
