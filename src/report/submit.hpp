// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/submit.hpp
// Purpose:       Posting a report to the Minor Planet Center: its test
//                endpoint, and its live one behind 2 locks; and the
//                record of what was posted.
// Created:       2026-12-13
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Source: the MPC's page on command-line submissions (saved as
// evidence/mpc/docs__mpc-ops-docs_observations_command-line-submissions
// .html). A report is a POST of 4 form fields: "ack", the acknowledgment
// message; "ac2", the address acknowledgments go to; "obj_type", optional;
// and "source", the file's text. The MPC asks that testing use
// .../submit_xml_test and .../submit_psv_test: "Please do not use the
// commands listed above for testing purposes", and "The test script runs
// the same basic checks as the functional script."
//
// The live addresses, from the same page: "For ADES XML formatted
// measurements: curl https://minorplanetcenter.net/submit_xml" and "For
// ADES PSV formatted measurements: curl
// https://minorplanetcenter.net/submit_psv". They are used in 1 function
// only, submit_live, which sends nothing unless both locks of requirement
// R-508 are open for the very text it is given: live submission is
// enabled, and an approval names that text by its SHA-256. The function
// works the checksum out itself from the text it is about to send; the
// caller cannot vouch for it.
//
// Stand-ins. The addresses can be replaced, for tests and rehearsals, by
// a root of the caller's own. To keep a rehearsal from reaching the MPC by
// a half-made configuration, submit_live refuses when the test address is
// a stand-in and the live one is not.
//
// What an answer means: the MPC's tutorial shows a submission ID returned
// for text that is no report at all, and says "the assignment of a
// submission-id does not mean that the ADES file passes validation". So an
// accepted post is a receipt, not a verdict.
//
// The contact address goes into the request and nowhere else: not into the
// record, not into any message.
#pragma once

#include <string>
#include <vector>

#include "http.hpp"

namespace objectica {

enum class Report_form { Xml, Psv };

// The MPC's values for "obj_type", from its upload form.
const std::vector<std::string> &mpc_object_types();

struct Submit_request {
    std::string content;        // the report's text
    Report_form form = Report_form::Xml;
    std::string message;        // "ack": a few words the MPC echoes back
    std::string contact;        // "ac2": where acknowledgments go
    std::string object_type;    // "obj_type"; empty to send none
    // The root the form's name is added to; empty for the MPC's.
    std::string test_root;
    // The same for the live endpoint (.../submit_xml or .../submit_psv is
    // added); empty for the MPC's.
    std::string live_root;
    double timeout_s = 120.0;
};

// Where a test submission of that form goes.
std::string test_submit_url(Report_form form, const std::string &test_root);

struct Submit_result {
    bool sent = false;          // a request left and an answer came back
    std::string url;
    long status = 0;            // the HTTP status
    std::string answer;         // what the MPC said, as it said it
    std::string error;          // why nothing was sent or nothing came back
};

// Posts the report to the test endpoint. Nothing leaves when the message,
// the contact address or the content is empty, or the object type is not
// 1 of the MPC's: the result then says why.
Submit_result submit_to_test(Http &http, const Submit_request &request);

// Whether `url` is 1 of the MPC's own submission addresses, test or
// live, of either form, and not a stand-in's.
bool is_mpc_address(const std::string &url);

// The address a report of that form is posted to for real. `live_root`
// replaces the MPC's own address, for a stand-in; empty means the MPC's.
std::string live_submit_url(Report_form form, const std::string &live_root);

// The 2 locks on the live endpoint, as the caller found them.
struct Live_permit {
    // Lock 1: live submission is enabled in this installation's settings.
    bool live_enabled = false;
    // Lock 2: the SHA-256 of the text a person approved for the live
    // endpoint; empty when there is no such approval.
    std::string approved_sha256;
};

// Posts the report to the MPC's LIVE endpoint. Sends nothing, and says why
// in `error`, unless live submission is enabled and the approved checksum
// is the SHA-256 of `request.content`, worked out here; and when the test
// address is a stand-in while the live one is not. Otherwise as
// submit_to_test. Never throws.
Submit_result submit_live(Http &http, const Submit_request &request,
    const Live_permit &permit);

// What is written down about a post: when, where, what (the file's name,
// size and SHA-256 and its count of observations), and the answer. The
// contact address is not in it.
struct Submit_record {
    std::string when_utc;
    std::string url;
    std::string file;
    long long bytes = 0;
    std::string sha256;
    long observations = 0;
    std::string message;
    std::string object_type;
    long status = 0;
    std::string answer;
    std::string error;
};

// Appends the record to <dir>/submissions.json (made if absent) and
// stores the text sent beside it as <dir>/sent/<sha256>.<xml|psv>. Throws
// std::runtime_error when either cannot be written.
void record_submission(const std::string &dir, const Submit_record &record,
    const std::string &content, Report_form form);

// The records kept in that folder, oldest first; none when there is no
// file.
std::vector<Submit_record> read_submissions(const std::string &dir);

}  // namespace objectica
