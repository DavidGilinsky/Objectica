// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/observatory.hpp
// Purpose:       The observer's own facts: sites and rigs, with each rig's
//                rule for mid-exposure time. Read from a file the observer
//                keeps; nothing here is built in (requirements R-104, R-105,
//                R-108, R-813).
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.4.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <optional>
#include <string>
#include <utility>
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

// What a report to the Minor Planet Center says of the telescope. Nothing
// here is assumed: a report is refused for a rig that leaves out the
// design, the aperture, the detector or the mode.
struct Telescope_facts {
    std::string name;       // optional
    std::string design;     // as "Refractor"; at most 35 characters
    std::string detector;   // as "CMOS"; at most 25 characters
    // The MPC's code for how positions were taken: "CMO" for a CMOS
    // camera, "CCD" for a CCD.
    std::string mode;
    std::optional<double> aperture_m;
    std::optional<double> f_ratio;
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
    Telescope_facts telescope;
};

// How the observer's archive names its folders, so that facts a filing tool
// has already decided (above all the rig) can be read back from a path.
struct Archive_layout {
    // Folders under which the layout applies. A path is read against the
    // longest root it lies under, so 1 root may be inside another (the
    // minor planets' lights/MPC inside lights).
    std::vector<std::string> roots;
    // One entry per folder level below a root. "{rig}", "{object}",
    // "{night}" and "{filter}" capture that level's name; "{}" skips a
    // level; anything else must match the name exactly.
    std::vector<std::string> levels;
};

// Where reference stars come from: the "catalog" section. Everything is
// optional; what is unset takes the catalog code's own default.
struct Catalog_config {
    // Whether a catalog service may be asked over the network for a field
    // the cache does not hold. False unless the observer sets it: Objectica
    // contacts no outside service unasked.
    bool online = false;
    std::string url;            // the query service; empty for the default
    std::string cache_dir;      // empty for the user's cache folder
    std::optional<double> margin_deg;
    std::optional<double> fetch_faintest;
    std::optional<double> timeout_s;
    // Which catalog serves a field: "gaia" (the cache, and the service
    // when online) or "grappa3e" (the copy on disk under grappa3e_dir,
    // which needs no network). Empty is "gaia".
    std::string source;
    std::string grappa3e_dir;
};

// Where the outside data files are kept and fetched from (the MPC's orbit
// file, JPL's planetary files, the IERS files of the Earth's rotation).
// Nothing is fetched unless a person asks for it by name.
struct Data_config {
    std::string dir;            // empty for the user's data folder
    // A contact address for JPL, which asks automated clients for one. It
    // is sent to JPL's servers only, in the User-Agent, and only when the
    // person installing Objectica has entered it here. Empty sends none.
    std::string jpl_contact;
    // Another address for a file, by the file's name, for a mirror or a
    // copy on this machine (file://...). Empty uses the built-in ones.
    std::vector<std::pair<std::string, std::string>> sources;
};

// The Minor Planet Center's API. Off unless the observer turns it on:
// Objectica contacts no outside service unasked. A request carries an
// object's designation and nothing about the observer or the site.
struct Mpc_config {
    bool online = false;
    std::string url;                    // the API's root; empty for the MPC's
    std::optional<double> orbit_max_age_days;   // a cached orbit older than
                                        // this is fetched again; 30
    // The address the MPC acknowledges a report to, which its upload form
    // requires. It is sent to the MPC only, with a report the observer
    // asks to be sent, and is never printed. Empty unless entered here.
    std::string contact;
    // Where a test submission goes, in place of the MPC's test endpoint
    // with the report's form (.../submit_xml_test or .../submit_psv_test
    // is added). For a stand-in server; empty for the MPC's.
    std::string submit_test_root;
    // The same for the live endpoint (.../submit_xml or .../submit_psv is
    // added), and for the interface that says what became of a
    // submission (the whole address). For a stand-in server in a
    // rehearsal; empty for the MPC's. A live submission is refused when
    // the test root is a stand-in and the live one is not.
    std::string submit_live_root;
    std::string submission_status_url;
};

// N.I.N.A., the capture program: where the site's template sequence is,
// where a night's sequences go, and the clock N.I.N.A. reads its times
// from. A sequence's times are clock times on the observatory computer,
// with no date and no zone (docs/design-nina-sequences.md, section 3).
struct Nina_config {
    std::string template_path;      // "template": the site's own sequence
    std::string sequence_folder;    // where sequences are written
    std::string time_zone;          // the observatory computer's, as an
                                    // IANA name
    // Time allowed in a window before its first exposure: slewing,
    // centering, focusing, guiding. Unset for the command's default.
    std::optional<double> preparation_minutes;
    std::string api;                // the Advanced API's address; unused
};

// Where Objectica's database is. Everything here is the installation's
// own; nothing is compiled in. The password is not in this file: it comes
// from the environment variable OBJECTICA_DB_PASSWORD, or from the file
// named here, which only its owner may be able to read.
struct Database_config {
    std::string host;           // empty with a socket, or for the default
    int port = 0;               // 0 for the server's usual port
    std::string socket;         // a Unix socket path; used when not empty
    std::string name;           // the database; empty means "objectica"
    std::string user;
    std::string password_file;
    // True when the section was present, so that a command needing the
    // database can say it is not configured.
    bool present = false;
};

// Who and what a report names. All of it comes from the observer's own
// file; nothing is compiled in.
struct Report_config {
    // The observatory code. Empty means none is assigned yet, and a report
    // carries the MPC's placeholder for that.
    std::string mpc_code;
    std::string observatory_name;       // optional
    // Names as the MPC wants them: initials, then the surname, a space
    // between each part, as "E. X. Ample".
    std::string submitter;
    std::string institution;            // optional
    std::vector<std::string> observers;
    std::vector<std::string> measurers;
    // Where the site's position came from, in a few words, for the comment
    // line of a code application, as "GPS".
    std::string position_source;
};

struct Observatory {
    Archive_layout archive;
    Report_config report;
    Mpc_config mpc;
    Nina_config nina;
    Database_config database;
    Catalog_config catalog;
    Data_config data;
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
// Reads the file at `path`. Throws std::runtime_error naming the path if the
// file cannot be opened or parse_observatory refuses it.
Observatory load_observatory(const std::string &path);

// The site with this name, or null.
const Site *find_site(const Observatory &obs, const std::string &name);
// The rig with this name, or null.
const Rig *find_rig(const Observatory &obs, const std::string &name);

// What a frame's place in the archive says about it. Empty fields were not
// captured. `in_archive` is false when the path is under no root or does
// not fit the layout, in which case every field is empty.
struct Path_facts {
    bool in_archive = false;
    std::string rig;
    std::string object;
    std::string night;
    std::string filter;
};

// Reads what the layout captures from a path. The folders below the first root
// the path lies under are matched to the levels in order; folders below the
// last level are not looked at, and a path with fewer folders than levels does
// not fit.
Path_facts read_archive_path(const Archive_layout &layout,
    const std::string &path);

// Where a frame's rig name came from.
enum class Rig_source {
    None,          // no rig could be named
    ArchivePath,   // the folder the filing tool put the frame in
    MatchRules     // this file's own match conditions
};

struct Rig_identity {
    std::string name;             // empty when source is None
    Rig_source source = Rig_source::None;
    // The entry in the observatory file carrying this rig's settings (time
    // rule and so on). Null when the name has no entry here.
    const Rig *settings = nullptr;
    std::vector<std::string> warnings;
};

// Names the rig of a frame. A name already assigned by the filing tool
// (read from the archive path) is trusted first, so the rig is defined in
// one place; this file's match rules are the fallback. When both give a
// name and they differ, the archive's stands and the difference is
// reported. A name with no settings entry is reported too.
Rig_identity identify_rig(const Observatory &obs, const Frame_meta &meta,
    long width, long height, const Path_facts &path_facts);

// The source in words, for display: "archive path", "match rules" or "none".
const char *rig_source_name(Rig_source source);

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

// The clock kind as the observatory file spells it: "unknown", "network",
// "gps" or "gps_pps".
const char *clock_kind_name(Clock_kind kind);

}  // namespace objectica
