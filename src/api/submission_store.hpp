// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/submission_store.hpp
// Purpose:       A person's approval to send a report, and the sending of
//                an approved report to the Minor Planet Center's test
//                endpoint, each kept on record.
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
// Only the MPC's TEST endpoint can be reached from here. The live
// endpoints, with the 2 locks requirement R-508 puts on them, are step 7b;
// asking for "live" is refused.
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

// Records an approval of the report for `purpose` ("test"; "live" is
// refused until step 7b) by `user`, naming the report's text by its
// SHA-256. Returns the approval's id, or nothing when no report has that
// id. Throws Send_refused when the report may not be approved.
std::optional<long long> approve_report(Database &db, long long report_id,
    const std::string &purpose, const std::string &user,
    const std::string &software);

// What a sending came to.
struct Sent_report {
    long long submission_id = 0;    // the row recorded here
    bool received = false;          // an answer came back with status 200
    long status = 0;
    std::string answer;             // what the MPC said, as it said it
    std::string mpc_id;             // the MPC's submission ID, if it gave one
    std::string error;              // why nothing came back, if nothing did
};

// Sends the report's PSV to `endpoint` ("test") when an approval for that
// endpoint names the file as it is now, and records the sending whatever
// came back. Returns nothing when no report has that id. Throws
// Send_refused when the report may not be sent, is not approved, or no
// contact address is set.
std::optional<Sent_report> send_report(Database &db,
    const Send_context &context, long long report_id,
    const std::string &endpoint, const std::string &user);

// The MPC's submission ID in an answer of the form "... Submission ID is
// <id>", or empty when the answer holds none.
std::string mpc_submission_id(const std::string &answer);

// For a report's page: {"approvals": [...], "submissions": [...],
// "fault": the reason it may not be approved or sent, or null}.
std::string sending_json(Database &db, long long report_id);

}  // namespace objectica
