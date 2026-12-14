// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/submit.hpp
// Purpose:       Posting a report to the Minor Planet Center's test
//                endpoint, and the record of what was posted.
// Created:       2026-12-13
// Last Modified: 2026-12-13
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
// Only the test endpoints are built. The live ones (.../submit_xml and
// .../submit_psv) are not in this code at all: requirement R-508 puts them
// behind 2 locks that do not exist yet.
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
