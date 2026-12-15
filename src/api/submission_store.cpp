// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/submission_store.cpp
// Purpose:       A person's approval to send a report, and the sending of
//                an approved report to the Minor Planet Center's test
//                endpoint, each kept on record.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "submission_store.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include "json.hpp"
#include "review_store.hpp"
#include "sha256.hpp"
#include "submit.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// The whole of a file, or nothing when it cannot be read.
std::optional<std::string>
whole_file(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// What both approving and sending read of a report.
struct Report_row {
    std::string state;
    std::string psv_path;
    std::string psv_sha256;
};

// The report's row, or nothing when no report has that id.
std::optional<Report_row>
report_row(Database &db, long long report_id)
{
    const Db_rows rows = db.query("SELECT state, psv_path, psv_sha256"
        " FROM report WHERE id = ?", {std::to_string(report_id)});
    if (rows.rows.empty()) {
        return std::nullopt;
    }
    Report_row out;
    out.state = rows.rows.front().at(0).value_or(std::string());
    out.psv_path = rows.rows.front().at(1).value_or(std::string());
    out.psv_sha256 = rows.rows.front().at(2).value_or(std::string());
    return out;
}

// The first reason a report may not be approved or sent, or empty.
std::string
fault_of(Database &db, long long report_id, const Report_row &report)
{
    if (report.state != "valid") {
        return report.state == "not checked" ?
            "the report was not checked against the MPC's schema, so it "
            "is not known to be valid" :
            "the report is not valid: the checks found errors";
    }
    const std::optional<std::string> text = whole_file(report.psv_path);
    if (!text) {
        return "the report's file is not where it was written";
    }
    if (sha256_of(*text) != report.psv_sha256) {
        return "the report's file has changed since it was built";
    }
    const std::string id = std::to_string(report_id);
    const Db_value orphaned = db.one("SELECT COUNT(*) FROM report_position"
        " WHERE report_id = ? AND known_position_id IS NULL", {id});
    if (orphaned.value_or("0") != "0") {
        return *orphaned + " of its positions no longer lead back to a "
            "measured row (the night was recorded again); build the "
            "report again";
    }
    const Db_value rejected = db.one("SELECT COUNT(*) FROM report_position"
        " rp WHERE rp.report_id = ? AND (SELECT r.decision FROM review r"
        " WHERE r.known_position_id = rp.known_position_id"
        " ORDER BY r.id DESC LIMIT 1) = 'reject'", {id});
    if (rejected.value_or("0") != "0") {
        return *rejected + " of its positions have been rejected since it "
            "was built; build the report again";
    }
    const Db_value unaccepted = db.one("SELECT COUNT(*) FROM"
        " report_position rp JOIN known_position k"
        " ON k.id = rp.known_position_id JOIN track t"
        " ON t.frame_set_id = k.frame_set_id AND t.`object` = k.`object`"
        " WHERE rp.report_id = ? AND COALESCE((SELECT r.decision FROM"
        " review r WHERE r.track_id = t.id ORDER BY r.id DESC LIMIT 1),"
        " '') <> 'accept'", {id});
    if (unaccepted.value_or("0") != "0") {
        return *unaccepted + " of its positions belong to an object's "
            "night that is no longer accepted; build the report again";
    }
    return std::string();
}

}  // namespace

// The reason, or empty, or nothing for an unknown report.
std::optional<std::string>
report_send_fault(Database &db, long long report_id)
{
    const std::optional<Report_row> report = report_row(db, report_id);
    if (!report) {
        return std::nullopt;
    }
    return fault_of(db, report_id, *report);
}

// Checks the report and records the approval with its checksum.
std::optional<long long>
approve_report(Database &db, long long report_id,
    const std::string &purpose, const std::string &user,
    const std::string &software)
{
    if (purpose == "live") {
        throw Send_refused("approval for the MPC's live endpoint is not "
            "built yet; a report can be approved for the test endpoint");
    }
    if (purpose != "test") {
        throw Send_refused("purpose is 'test'");
    }
    if (user.empty()) {
        throw Send_refused("an approval needs a user");
    }
    const std::optional<Report_row> report = report_row(db, report_id);
    if (!report) {
        return std::nullopt;
    }
    const std::string fault = fault_of(db, report_id, *report);
    if (!fault.empty()) {
        throw Send_refused(fault);
    }
    Transaction tx(db);
    db.execute("INSERT INTO approval (report_id, purpose, sha256,"
        " user_name, approved_at, program) VALUES (?, ?, ?, ?,"
        " UTC_TIMESTAMP(), ?)", {std::to_string(report_id), purpose,
        report->psv_sha256, user, software});
    const long long id = std::atoll(db.one("SELECT LAST_INSERT_ID()")
        .value_or("0").c_str());
    audit(db, user, "report approved for " + purpose, "report " +
        std::to_string(report_id), "sha256 " + report->psv_sha256);
    tx.commit();
    return id;
}

// The text after "Submission ID is ", to the end of its word.
std::string
mpc_submission_id(const std::string &answer)
{
    const std::string lead = "Submission ID is ";
    const std::size_t at = answer.find(lead);
    if (at == std::string::npos) {
        return std::string();
    }
    std::size_t end = at + lead.size();
    while (end < answer.size() && answer[end] != ' ' &&
        answer[end] != '\n' && answer[end] != '\r' && answer[end] != '<' &&
        answer[end] != '"') {
        ++end;
    }
    return answer.substr(at + lead.size(), end - at - lead.size());
}

// Checks everything again, sends the bytes the approval names, and
// records what came back.
std::optional<Sent_report>
send_report(Database &db, const Send_context &context, long long report_id,
    const std::string &endpoint, const std::string &user)
{
    if (endpoint == "live") {
        throw Send_refused("sending to the MPC's live endpoint is not "
            "built yet; a report can be sent to the test endpoint");
    }
    if (endpoint != "test") {
        throw Send_refused("endpoint is 'test'");
    }
    if (user.empty()) {
        throw Send_refused("sending needs a user");
    }
    const std::optional<Report_row> report = report_row(db, report_id);
    if (!report) {
        return std::nullopt;
    }
    const std::string fault = fault_of(db, report_id, *report);
    if (!fault.empty()) {
        throw Send_refused(fault);
    }
    // The bytes to send are read once and checked against the approval;
    // what is approved, checked and sent is 1 string.
    const std::optional<std::string> text = whole_file(report->psv_path);
    if (!text) {
        throw Send_refused("the report's file is not where it was written");
    }
    const std::string sum = sha256_of(*text);
    const std::string id = std::to_string(report_id);
    const Db_value approval = db.one("SELECT id FROM approval"
        " WHERE report_id = ? AND purpose = ? AND sha256 = ?"
        " ORDER BY id DESC LIMIT 1", {id, endpoint, sum});
    if (!approval) {
        throw Send_refused("the report has not been approved for the " +
            endpoint + " endpoint");
    }
    if (context.contact.empty()) {
        throw Send_refused("no contact address is set for the MPC to "
            "acknowledge to (OBJECTICA_MPC_CONTACT, or mpc.contact in the "
            "observatory file)");
    }
    if (!context.http) {
        throw Send_refused("this server has no way to the network");
    }

    Submit_request request;
    request.content = *text;
    request.form = Report_form::Psv;
    request.message = context.software + " report " + id;
    request.contact = context.contact;
    request.test_root = context.test_root;
    const std::unique_ptr<Http> http = context.http();
    const Submit_result result = submit_to_test(*http, request);

    Sent_report out;
    out.status = result.status;
    out.answer = result.answer;
    out.error = result.error;
    out.received = result.sent && result.status == 200;
    out.mpc_id = out.received ? mpc_submission_id(result.answer) :
        std::string();
    Transaction tx(db);
    db.execute("INSERT INTO submission (report_id, approval_id, endpoint,"
        " url, form, sha256, sent_at, received, http_status, answer, mpc_id,"
        " error, user_name, program) VALUES (?, ?, ?, ?, 'psv', ?,"
        " UTC_TIMESTAMP(), ?, ?, ?, ?, ?, ?, ?)",
        {id, *approval, endpoint, result.url, sum,
        std::string(out.received ? "1" : "0"), std::to_string(out.status),
        out.answer.substr(0, 60000), out.mpc_id.empty() ? Db_value() :
        Db_value(out.mpc_id.substr(0, 80)), out.error.substr(0, 60000),
        user, context.software});
    out.submission_id = std::atoll(db.one("SELECT LAST_INSERT_ID()")
        .value_or("0").c_str());
    audit(db, user, "report sent to " + endpoint, "report " + id,
        out.received ? "received, status 200" + (out.mpc_id.empty() ?
        std::string() : ", ID " + out.mpc_id) : "not received: status " +
        std::to_string(out.status) + " " + out.error.substr(0, 200));
    tx.commit();
    return out;
}

// The approvals and submissions of a report, and whether it may be sent.
std::string
sending_json(Database &db, long long report_id)
{
    const std::string id = std::to_string(report_id);
    Json out;
    Json approvals = Json::array();
    const Db_rows approved = db.query("SELECT id, purpose, sha256,"
        " user_name, approved_at FROM approval WHERE report_id = ?"
        " ORDER BY id", {id});
    for (const auto &row : approved.rows) {
        approvals.push_back({{"id", std::atoll(row.at(0).value_or("0")
            .c_str())}, {"purpose", row.at(1).value_or("")},
            {"sha256", row.at(2).value_or("")},
            {"user", row.at(3).value_or("")},
            {"at", row.at(4).value_or("")}});
    }
    out["approvals"] = std::move(approvals);
    Json submissions = Json::array();
    const Db_rows sent = db.query("SELECT id, endpoint, url, sha256,"
        " sent_at, received, http_status, answer, mpc_id, error, user_name"
        " FROM submission WHERE report_id = ? ORDER BY id", {id});
    for (const auto &row : sent.rows) {
        submissions.push_back({{"id", std::atoll(row.at(0).value_or("0")
            .c_str())}, {"endpoint", row.at(1).value_or("")},
            {"url", row.at(2).value_or("")},
            {"sha256", row.at(3).value_or("")},
            {"at", row.at(4).value_or("")},
            {"received", row.at(5).value_or("0") == "1"},
            {"status", std::atoll(row.at(6).value_or("0").c_str())},
            {"answer", row.at(7).value_or("")},
            {"mpc_id", row.at(8) ? Json(*row.at(8)) : Json(nullptr)},
            {"error", row.at(9).value_or("")},
            {"user", row.at(10).value_or("")}});
    }
    out["submissions"] = std::move(submissions);
    const std::optional<std::string> fault = report_send_fault(db, report_id);
    out["fault"] = fault && !fault->empty() ? Json(*fault) : Json(nullptr);
    return out.dump();
}

}  // namespace objectica
