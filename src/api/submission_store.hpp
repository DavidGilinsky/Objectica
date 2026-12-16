// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/submission_store.hpp
// Purpose:       A person's approval to send a report, the sending of an
//                approved report to the Minor Planet Center's test
//                endpoint or, behind 2 locks, its live one, and what the
//                MPC then says became of it; each kept on record.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Requirement R-401: no measurement leaves the machine without an explicit
// approval by a person. Here that means:
//
//   - An approval is a record made by a signed-in person for 1 report and
//     1 endpoint. It names the report by the SHA-256 of the text that will
//     be sent (the PSV file), so it is an approval of those bytes and no
//     others.
//   - Sending needs such an approval whose checksum is that of the file as
//     it is on disk at the moment of sending.
//
// A report can be approved, and sent, only while all of this holds, and it
// is checked again at each step, since things change between them:
//
//   - it is valid: both layers of checking passed when it was built;
//   - its file is still the file that was recorded;
//   - every position in it still leads back to a measured row (the night
//     was not recorded again since);
//   - none of those positions has been rejected since, and the night of
//     each is still accepted.
//
// The live endpoint (requirement R-508) is behind 2 locks, and both are
// read from the database at the moment of sending:
//
//   1. the setting "mpc.live_enabled", off unless a person turned it on;
//   2. an approval for the live endpoint that names the file as it is now.
//
// An approval for the live endpoint is given only for text the test
// endpoint has already received, and an approval for the test endpoint
// never serves for the live one. The posting itself is submit_live in
// src/report/submit.hpp, which checks both locks again against the bytes
// it is handed.
//
// A position that has been received by the live endpoint is not sent
// there again: a report holding one is refused.
//
// What became of a live submission is asked of the MPC's submission
// status interface (saved as
// evidence/mpc/docs__mpc-ops-docs_apis_submission-status.html): a GET of
// https://data.minorplanetcenter.net/api/submission-status with the JSON
// body {"submission_id": ...}, answered with "accepted",
// "pipeline_entry_time" and "fault_events", or 404 "if the submission ID
// does not exist". The page states no limit on how often it may be asked;
// this code will not ask about 1 submission more often than once in 60
// seconds, which is its own choice. It is asked when a person asks, not on
// a timer: there is no daemon yet. The test endpoint's submission IDs are
// not known to that interface (observed 2026-12-14,
// evidence/m4/submit/status/), so only live submissions are asked about.
//
// The request goes out through an Http doorway the caller supplies. The
// server gives the real one (libcurl); the tests give a stand-in that
// reaches no network at all, so that no test can post to the MPC whatever
// address the code under test asks for.
//
// The contact address the MPC's form requires is given by the caller at
// each call, sent, and never written to the database, a file or a message.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

#include "database.hpp"
#include "http.hpp"
#include "report_store.hpp"

namespace objectica {

// What sending needs beside the database.
struct Send_context {
    // A doorway to the network for 1 request.
    std::function<std::unique_ptr<Http>()> http;
    // Where the MPC acknowledges to; empty when none is set, and then
    // nothing can be sent.
    std::string contact;
    // In place of the MPC's own test address, for a stand-in server; empty
    // for the MPC's.
    std::string test_root;
    // The same for the live address and for the status interface (the
    // whole address). A rehearsal sets all 3; live sending and status
    // asking are refused when the test root is a stand-in and theirs is
    // not, so a half-made rehearsal cannot reach the MPC.
    std::string live_root;
    std::string status_url;
    std::string software;       // "Objectica 0.3.0"
};

// Thrown when what is asked cannot be done as things stand: the report is
// not valid, was changed, was not approved, and so on. The text says why.
class Send_refused : public std::runtime_error {
public:
    // A refusal with this reason.
    explicit Send_refused(const std::string &why)
        : std::runtime_error(why) {}
};

// Empty when the report may be approved or sent; otherwise the first
// reason it may not. Nothing (no value) when no report has that id.
std::optional<std::string> report_send_fault(Database &db,
    long long report_id);

// Records an approval of the report for `purpose` ("test" or "live") by
// `user`, naming the report's text by its SHA-256. Returns the approval's
// id, or nothing when no report has that id. Throws Send_refused when the
// report may not be approved; for "live", also when live submission is not
// enabled or the test endpoint has not received this text.
// A sending counts for either only if it went where `roots` say
// sendings go now.
std::optional<long long> approve_report(Database &db, long long report_id,
    const std::string &purpose, const std::string &user,
    const std::string &software, const Send_roots &roots);

// What a sending came to.
struct Sent_report {
    long long submission_id = 0;    // the row recorded here
    bool received = false;          // an answer came back with status 200
    long status = 0;
    std::string answer;             // what the MPC said, as it said it
    std::string mpc_id;             // the MPC's submission ID, if it gave one
    std::string error;              // why nothing came back, if nothing did
};

// Sends the report's PSV to `endpoint` ("test" or "live") when an approval
// for that endpoint names the file as it is now, and records the sending
// whatever came back. Returns nothing when no report has that id. Throws
// Send_refused when the report may not be sent, is not approved for that
// endpoint, or no contact address is set; for "live", also when live
// submission is not enabled, when any of its positions was already
// received by the live endpoint, or when the addresses are half stand-in.
std::optional<Sent_report> send_report(Database &db,
    const Send_context &context, long long report_id,
    const std::string &endpoint, const std::string &user);

// The MPC's submission ID in an answer of the form "... Submission ID is
// <id>", or empty when the answer holds none.
std::string mpc_submission_id(const std::string &answer);

// What the MPC said of a submission.
struct Status_answer {
    long http_status = 0;       // 0 when nothing came back
    bool known = false;         // the MPC knows the submission (not 404)
    bool accepted = false;      // its "accepted"
    std::string pipeline_entry_time;    // empty while pending
    std::string faults;         // its "fault_events", as JSON text
    std::string error;          // why nothing came back, if nothing did
};

// Asks the MPC what became of a submission recorded here, and records the
// answer. `submission` is this database's id of the sending, not the
// MPC's. Returns nothing when there is no such sending. Throws
// Send_refused for a sending that was not to the live endpoint, was not
// received or got no ID, one asked about less than 60 seconds ago, or
// addresses that are half stand-in.
std::optional<Status_answer> ask_submission_status(Database &db,
    const Send_context &context, long long submission,
    const std::string &user);

// For a report's page: {"approvals": [...] each with "for_now": whether it
// was given for the address a sending would go to now, and "stand_in",
// "submissions": [...] each with
// the MPC's latest "status" if it was asked, "fault": the reason it may
// not be approved or sent, or null, "live_enabled": lock 1, and
// "test_received": whether the test endpoint has received this text, and
// "sent_live": whether any of its positions has been received by the live
// endpoint}. The last 2 count only sendings that went where `roots` say
// sendings go now, and each submission carries "stand_in": whether it
// went to an address that is not the MPC's.
std::string sending_json(Database &db, long long report_id,
    const Send_roots &roots);

}  // namespace objectica
