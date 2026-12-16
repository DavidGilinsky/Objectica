// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/report_store.hpp
// Purpose:       Reports built from what a person accepted: made from the
//                recorded nights, checked, written to files, and kept on
//                record with their checksums.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// What goes into a report (David's decision of 2026-12-15):
//   - only objects whose night was accepted (the latest decision about the
//     track is "accept");
//   - of those, every position that was found and kept, except the ones a
//     person rejected;
//   - then the report's own rules as 'objectica report' applies them: at
//     most 5 positions an object a night, none of an object with fewer
//     than 3, none with a suspect time, no trailed image fitted as a star.
//
// The positions are read again from each night's KNOWN table, the file the
// measurements were written to, and not from the database's copy of its
// rows, so a report holds what 'objectica report' would hold for the same
// table. The file must still be the one that was recorded: its SHA-256 is
// compared first, and a file that changed is refused.
//
// A report is written as <folder>/report_<first 16 digits of the PSV's
// SHA-256>.xml and .psv whether or not it is valid, and recorded with its
// state, the checks' findings, and both files' checksums. Nothing is sent.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ades_check.hpp"
#include "database.hpp"
#include "observatory.hpp"

namespace objectica {

// Where this installation's sendings go now: empty for the MPC's own
// addresses, or a stand-in's root for each (Mpc_config's
// submit_test_root and submit_live_root). A sending on record counts
// toward what may be done next only if it went where a sending would go
// now, so that a rehearsal against a stand-in neither opens nor closes
// anything for the MPC, nor the other way about.
struct Send_roots {
    std::string test_root;
    std::string live_root;
};


// What building a report needs beside the database.
struct Report_context {
    Observatory observatory;    // who and what a report names
    Ades_values values;         // the MPC's lists of valid values
    std::string schema_path;    // the MPC's schema; empty: not checked
    std::string folder;         // where the files are written
    std::string software;       // "Objectica 0.3.0"
};

// What is asked for.
struct Report_asked {
    bool application = false;   // an observatory code application
    std::vector<long long> nights;  // frame set ids; empty for every night
    std::string user;           // who asks
};

// What was built.
struct Report_built {
    long long id = 0;
    bool valid = false;
    long errors = 0;
    long positions = 0;
};

// Builds a report from the accepted objects of the nights asked for,
// writes its 2 files and records it. Throws std::runtime_error, saying
// why, when nothing is accepted, when a night's KNOWN table is gone or is
// no longer the file that was recorded, when no position is left to
// report, or when the files cannot be written; and Db_error when the
// database fails.
Report_built build_report_from_store(Database &db,
    const Report_context &context, const Report_asked &asked);

// {"reports": [...]}: every report, newest first, without its text.
std::string reports_json(Database &db);

// 1 report: its record, what the checks found, its positions, the text of
// both files, each null when the file is gone or is no longer the one
// recorded, and under "sending" its approvals, its submissions and the
// reason, if any, it may not be approved or sent now. Nothing when no
// report has that id.
std::optional<std::string> report_json(Database &db, long long id,
    const Send_roots &roots);

}  // namespace objectica
