// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/ades_check.hpp
// Purpose:       The 2 layers of checking an ADES file before it is called
//                valid: the MPC's schema, and the MPC's rules that the
//                schema cannot express.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Layer 1 is submit.xsd of the IAU-ADES repository, applied with libxml2:
// "We validate all submissions against the W3C schema submit.xsd" (MPC,
// ADES format page). The schema is not part of Objectica (its license is
// not established); 'objectica data fetch ades' brings it.
//
// Layer 2 is the rules below, each from a saved MPC page or the ADES
// description (evidence/mpc/; the research report under evidence/m3/mpc/
// quotes each one):
//   - mode, astCat, photCat, band and notes hold values of the MPC's
//     lists: "Use of an unlisted value in any of these fields will cause a
//     batch to be rejected." A band the list marks not allowed, or
//     deprecated ("restricted to submissions of historic astrometry"), is
//     an error; a deprecated catalog or note is a warning.
//   - Every stn equals the header's mpcCode.
//   - Uncertainties (rmsRA, rmsDec, rmsMag) show at most 2 significant
//     figures: more "may be rejected by the MPC".
//   - No object has a single position on a night: "the entire batch will
//     not be accepted". 2 on a night draws a warning, since the MPC asks
//     for 3 where possible.
//   - No 2 positions of an object at the same time, and none within 5
//     seconds and 2 arcseconds of another unless fltr differs (the MPC's
//     near-duplicate rule).
//   - Names are initials then surname with a space between each part.
//   - No value holds '|', and none holds '@': the MPC asks that contact
//     details stay out of a report.
//   - A fixed site gives no location fields (sys, ctr, pos1 to pos3).
//   - trkSub does not have the form of an MPC designation.
//   - 2 nights of an object in 1 file should carry trkSub (warning).
//   - Positions with more decimals than their uncertainty supports
//     (warning; "DP = CEILING(1 - LOG10(SIGMA))").
//
//   - With the MPC's list of observatory codes at hand, the code is 1
//     of them or XXX, the placeholder of a site without one.
//
// Not checked, because it cannot be from the file alone: that a number
// names a real object, and near-duplicates of positions sent in earlier
// reports.
#pragma once

#include <string>
#include <vector>

#include "ades.hpp"

namespace objectica {

struct Ades_code {
    std::string code;
    bool allowed = true;
    bool deprecated = false;
};

// The MPC's lists of valid values, from config/ades_values.json, which a
// script makes from the MPC's page.
struct Ades_values {
    std::string generated;      // the date the MPC's tables carry
    std::vector<Ades_code> modes;
    std::vector<Ades_code> catalogs;
    std::vector<Ades_code> bands;
    std::vector<Ades_code> notes;
    // The observatory codes the MPC has assigned. Empty when that list is
    // not at hand, and codes are then not checked.
    std::vector<std::string> stations;
};

// Takes the lists the MPC's API answered ('objectica data fetch lists'):
// its bands and catalogs replace the ones in `values`, and its
// observatory codes are taken. Each text may be empty, and its list is
// then left as it was. Throws std::runtime_error for a text that is not
// such a list.
void take_mpc_lists(Ades_values &values, const std::string &bands_json,
    const std::string &catalogs_json, const std::string &obscodes_json);

// The entry of the list with that code, or null.
const Ades_code *find_code(const std::vector<Ades_code> &list,
    const std::string &code);

// Throw std::runtime_error when the text is not such a file or a list is
// empty.
Ades_values parse_ades_values(const std::string &json_text);
// The same from a file. Also throws std::runtime_error when the file cannot be
// read; the path leads every message.
Ades_values load_ades_values(const std::string &path);

struct Ades_finding {
    bool error = true;      // false for a warning
    std::string text;
};

// Layer 2. An empty answer, or warnings only, means the rules hold.
std::vector<Ades_finding> check_ades_rules(const Ades_file &file,
    const Ades_values &values);

// Layer 1. What the schema objects to in the XML text, 1 entry each;
// empty when the document is valid. Throws std::runtime_error when the
// schema file cannot be read or is not a schema.
std::vector<std::string> check_ades_schema(const std::string &xml_text,
    const std::string &schema_path);

// True for "E. X. Ample": 1 or more initials, each ending in a period,
// then 1 or more words of surname, single spaces between.
bool is_mpc_name(const std::string &name);

// Which tracklet each time belongs to, counted from 0 in time order: a
// gap of more than 12 hours starts the next. Times are seconds on any
// common scale, in any order.
std::vector<int> tracklets_of(const std::vector<double> &seconds);

}  // namespace objectica
