// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/report_builder.hpp
// Purpose:       From measured positions to a report with the verdict of
//                both layers of checking, in 1 call, for a caller that is
//                not the command line.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The steps are those 'objectica report' takes: choose the positions
// (select_positions), build the ADES file (build_ades), write it as XML and
// as PSV, read the PSV back and require it to be the same report, check the
// XML against the MPC's schema, check the MPC's rules beyond the schema,
// and for an observatory code application its rules too. Nothing is written
// to disk and nothing is sent.
//
// A report is valid only when the schema was checked and neither layer
// found an error. Without a schema to check against it is at best "not
// checked", never valid.
#pragma once

#include <string>
#include <vector>

#include "ades.hpp"
#include "ades_check.hpp"
#include "observatory.hpp"
#include "report.hpp"

namespace objectica {

// A report and what the checks made of it.
struct Checked_report {
    Report_selection chosen;            // the positions kept, and the notes
    Ades_file file;
    std::string xml;
    std::string psv;
    bool application = false;
    bool schema_checked = false;
    std::vector<std::string> schema_errors;
    std::vector<Ades_finding> findings;     // the MPC's rules, then the
                                            // application's when it is one
    std::vector<Application_object> progress;   // an application's objects
    // How many errors both layers found; warnings are not counted.
    long errors() const;
    // True when the schema was checked and there is no error.
    bool valid() const;
};

// Builds and checks a report from `positions`. `schema_path` is the MPC's
// schema, or empty to leave that layer out. `software` goes in the report,
// for example "Objectica 0.3.0". Throws std::runtime_error when no
// position is left to report after the choosing, when the schema named
// cannot be read, or when the PSV does not read back as the report the
// XML holds (a fault in this program), and whatever build_ades throws for an observatory file that lacks what a
// report must name.
Checked_report make_report(std::vector<Report_position> positions,
    const Observatory &observatory, const Report_options &options,
    bool application, const Ades_values &values,
    const std::string &schema_path, const std::string &software);

}  // namespace objectica
