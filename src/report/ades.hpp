// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/ades.hpp
// Purpose:       An ADES file (the Minor Planet Center's report format) as
//                the words it holds, written and read as XML and as PSV,
//                and the printing of numbers the way ADES asks for them.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Source: "ADES: Astrometry Data Exchange Standard" (IAU, ADES_Description,
// title page 16-Mar-2026) and the submission schema submit.xsd of the
// IAU-ADES repository. Both are saved under evidence/mpc/.
//
// A file here is words only: every value is the text that goes on the page.
// The rules the MPC applies are about that text (how many digits, which
// codes), so a file read from disk and a file about to be written are
// checked by the same code. XML and PSV carry the same content: the MPC
// "convert[s] PSV submissions to XML for validation".
//
// Not handled: observations other than the ones a block lists flat (the
// location group of a roving observer is read as plain fields), and
// anything outside an obsBlock, which a submission may not hold.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "utc_time.hpp"

namespace objectica {

// 1 child of obsContext: "observatory", "submitter", "telescope" and so
// on, with its own children in order. fundingSource alone has a value and
// no children.
struct Ades_group {
    std::string name;
    std::string value;
    std::vector<std::pair<std::string, std::string>> children;

    // The first child of that name, or null.
    const std::string *child(const std::string &wanted) const;
};

// 1 observation: its fields in order.
struct Ades_record {
    std::vector<std::pair<std::string, std::string>> fields;

    // The text of the first field of that name, or null.
    const std::string *find(const std::string &wanted) const;
    // The field's text, or "" when the record has none.
    std::string get(const std::string &wanted) const;
};

struct Ades_block {
    std::vector<Ades_group> context;
    // The kind of observation: "optical" for every record Objectica
    // writes. PSV does not state it; a block read from PSV is "optical".
    std::string kind = "optical";
    std::vector<Ades_record> records;

    // The first group of the context with that name, or null.
    const Ades_group *group(const std::string &wanted) const;
};

struct Ades_file {
    std::string version = "2022";
    std::vector<Ades_block> blocks;
};

// The fields of an optical observation in the order the submission schema
// fixes (OpticalType in submit.xsd).
const std::vector<std::string> &ades_optical_order();

// The file as XML: the preamble, UTF-8, 2 spaces a level. Fields are
// written in each record's own order.
std::string write_ades_xml(const Ades_file &file);

// The file as PSV: the version line, the header lines, and per block 1
// line of column names and 1 line per observation, padded to line up. The
// columns are the fields any record of the block has, in the schema's
// order; fields the schema does not know follow in the order met.
std::string write_ades_psv(const Ades_file &file);

// Throw std::runtime_error with the reason when the text is not an ADES
// file of that form. Values come back with blanks trimmed from both ends.
Ades_file read_ades_xml(const std::string &text);
// The same for PSV text. Every block read from it is "optical".
Ades_file read_ades_psv(const std::string &text);

// ---- Printing numbers ----

// UTC as ADES wants it: ISO 8601 ending in Z, with 0 to 6 decimals of a
// second, rounded.
std::string ades_time(Utc_time when, int decimals);

// How many digits after the decimal point a value of that uncertainty
// takes: "DP = CEILING(1 - LOG10(SIGMA))", held to 0 through `most`.
// sigma is in the value's own unit and must be above 0.
int ades_decimals(double sigma, int most);

// An uncertainty with 2 significant figures and no exponent, as "0.15",
// "1.2", "12" or "0.0031". The value must be above 0; it is never printed
// as 0.
std::string ades_uncertainty(double value);

// A number with that many decimals, without a sign when it is not
// negative and never "-0".
std::string ades_fixed(double value, int decimals);

// How many significant figures a printed number shows: "0.15" 2, "0.150"
// 3, "12" 2, "120" 2 (trailing zeros of a whole number do not count).
// 0 when the text is not a plain decimal number.
int significant_figures(const std::string &text);

// How many digits follow the decimal point; 0 with no point.
int decimals_of(const std::string &text);

}  // namespace objectica
