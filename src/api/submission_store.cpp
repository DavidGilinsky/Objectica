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
#include "settings.hpp"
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

// True when the test endpoint has received exactly this text of the
// report.
bool
test_received(Database &db, const std::string &report_id,
    const std::string &sha256, const Send_roots &roots)
{
    return db.one("SELECT id FROM submission WHERE report_id = ? AND"
        " endpoint = 'test' AND received = 1 AND sha256 = ? AND url = ?"
        " LIMIT 1", {report_id, sha256,
        test_submit_url(Report_form::Psv, roots.test_root)}).has_value();
}

// How many of the report's positions the live endpoint has already
// received in another sending, and in which report, as words; empty when
// none has.
std::string
already_sent_live(Database &db, const std::string &report_id,
    const Send_roots &roots)
{
    const Db_rows rows = db.query("SELECT COUNT(*), MIN(other.report_id)"
        " FROM report_position mine JOIN report_position other"
        " ON other.`object` = mine.`object` AND other.`utc` = mine.`utc`"
        " WHERE mine.report_id = ? AND other.report_id IN (SELECT"
        " s.report_id FROM submission s WHERE s.endpoint = 'live' AND"
        " s.received = 1 AND s.url = ?)", {report_id,
        live_submit_url(Report_form::Psv, roots.live_root)});
    const std::string count = rows.rows.front().at(0).value_or("0");
    if (count == "0") {
        return std::string();
    }
    return count + " of its positions have already been received by the "
        "MPC's live endpoint, in report " +
        rows.rows.front().at(1).value_or("?") +
        "; a position is not sent twice";
}

// True when a rehearsal is half made: the test address is a stand-in and
// `other` (the live root or the status address) is the MPC's own.
bool
half_stand_in(const Send_context &context, const std::string &other)
{
    return !context.test_root.empty() && other.empty();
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

// The address a sending for `purpose` ("test" or "live") goes to now.
std::string
address_now(const std::string &purpose, const Send_roots &roots)
{
    return purpose == "live" ?
        live_submit_url(Report_form::Psv, roots.live_root) :
        test_submit_url(Report_form::Psv, roots.test_root);
}

// Checks the report and records the approval with its checksum.
std::optional<long long>
approve_report(Database &db, long long report_id,
    const std::string &purpose, const std::string &user,
    const std::string &software, const Send_roots &roots)
{
    if (purpose != "test" && purpose != "live") {
        throw Send_refused("purpose is 'test' or 'live'");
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
    if (purpose == "live") {
        if (!setting_on(db, k_setting_live)) {
            throw Send_refused("live submission is not enabled in this "
                "installation");
        }
        if (!test_received(db, std::to_string(report_id),
                report->psv_sha256, roots)) {
            throw Send_refused("the MPC's test endpoint has not received "
                "this report; send it there first");
        }
        const std::string sent =
            already_sent_live(db, std::to_string(report_id), roots);
        if (!sent.empty()) {
            throw Send_refused(sent);
        }
    }
    Transaction tx(db);
    db.execute("INSERT INTO approval (report_id, purpose, sha256,"
        " user_name, approved_at, program, url) VALUES (?, ?, ?, ?,"
        " UTC_TIMESTAMP(), ?, ?)", {std::to_string(report_id), purpose,
        report->psv_sha256, user, software, address_now(purpose, roots)});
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
    if (endpoint != "test" && endpoint != "live") {
        throw Send_refused("endpoint is 'test' or 'live'");
    }
    const bool live = endpoint == "live";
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
    // An approval serves only for the address it was given for: one
    // given in a rehearsal against a stand-in does not serve for the MPC.
    const Send_roots roots{context.test_root, context.live_root};
    const std::string address = address_now(endpoint, roots);
    const Db_value approval = db.one("SELECT id FROM approval"
        " WHERE report_id = ? AND purpose = ? AND sha256 = ? AND url = ?"
        " ORDER BY id DESC LIMIT 1", {id, endpoint, sum, address});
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
    // The live endpoint's locks and its own refusals, read now.
    Live_permit permit;
    if (live) {
        permit.live_enabled = setting_on(db, k_setting_live);
        if (!permit.live_enabled) {
            throw Send_refused("live submission is not enabled in this "
                "installation");
        }
        if (half_stand_in(context, context.live_root)) {
            throw Send_refused("the test address is a stand-in and the "
                "live one is the MPC's own; set both to stand-ins for a "
                "rehearsal, or neither");
        }
        const std::string sent = already_sent_live(db, id, roots);
        if (!sent.empty()) {
            throw Send_refused(sent);
        }
        if (!test_received(db, id, sum, roots)) {
            throw Send_refused("the MPC's test endpoint has not received "
                "this report; send it there first");
        }
        // The checksum the approval row names, as the database holds it.
        permit.approved_sha256 = db.one("SELECT sha256 FROM approval"
            " WHERE id = ?", {*approval}).value_or(std::string());
    }

    Submit_request request;
    request.content = *text;
    request.form = Report_form::Psv;
    request.message = context.software + " report " + id;
    request.contact = context.contact;
    request.test_root = context.test_root;
    request.live_root = context.live_root;
    const std::unique_ptr<Http> http = context.http();
    const Submit_result result = live ?
        submit_live(*http, request, permit) :
        submit_to_test(*http, request);
    if (live && !result.sent && result.status == 0 &&
        result.error.rfind("the MPC did not answer", 0) != 0) {
        // The posting function itself refused: nothing left, so there is
        // no sending to record.
        throw Send_refused(result.error);
    }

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

// Asks the status interface about a live submission and records the
// answer as it came.
std::optional<Status_answer>
ask_submission_status(Database &db, const Send_context &context,
    long long submission, const std::string &user)
{
    const std::string id = std::to_string(submission);
    const Db_rows rows = db.query("SELECT endpoint, received, mpc_id"
        " FROM submission WHERE id = ?", {id});
    if (rows.rows.empty()) {
        return std::nullopt;
    }
    const auto &row = rows.rows.front();
    if (row.at(0).value_or("") != "live") {
        throw Send_refused("only a submission to the live endpoint can be "
            "asked about; the MPC keeps no status for the test endpoint's");
    }
    if (row.at(1).value_or("0") != "1" || !row.at(2) || row.at(2)->empty()) {
        throw Send_refused("that submission was not received, or the MPC "
            "gave it no ID, so there is nothing to ask about");
    }
    if (db.one("SELECT id FROM submission_status WHERE submission_id = ?"
            " AND asked_at > UTC_TIMESTAMP() - INTERVAL 60 SECOND LIMIT 1",
            {id})) {
        throw Send_refused("the MPC was asked about this submission less "
            "than 60 seconds ago");
    }
    if (half_stand_in(context, context.status_url)) {
        throw Send_refused("the test address is a stand-in and the status "
            "address is the MPC's own; set both for a rehearsal, or "
            "neither");
    }
    if (!context.http) {
        throw Send_refused("this server has no way to the network");
    }
    const std::string url = context.status_url.empty() ?
        "https://data.minorplanetcenter.net/api/submission-status" :
        context.status_url;
    Json body;
    body["submission_id"] = *row.at(2);
    const std::unique_ptr<Http> http = context.http();
    const Http_response answer = http->send_json("GET", url, body.dump(),
        60.0);

    Status_answer out;
    out.http_status = answer.status;
    out.error = answer.status == 0 ? answer.error : std::string();
    Db_value accepted;
    if (answer.status == 200) {
        const Json said = Json::parse(answer.body, nullptr, false);
        if (said.is_object()) {
            out.known = true;
            const auto a = said.find("accepted");
            if (a != said.end() && a->is_boolean()) {
                out.accepted = a->get<bool>();
                accepted = std::string(out.accepted ? "1" : "0");
            }
            const auto t = said.find("pipeline_entry_time");
            if (t != said.end() && t->is_string()) {
                out.pipeline_entry_time = t->get<std::string>();
            }
            const auto f = said.find("fault_events");
            out.faults = f != said.end() ? f->dump() : "[]";
        }
    }
    Transaction tx(db);
    db.execute("INSERT INTO submission_status (submission_id, asked_at,"
        " http_status, accepted, pipeline_entry_time, faults, answer,"
        " user_name) VALUES (?, UTC_TIMESTAMP(), ?, ?, ?, ?, ?, ?)",
        {id, std::to_string(out.http_status), accepted,
        out.pipeline_entry_time.empty() ? Db_value() :
        Db_value(out.pipeline_entry_time.substr(0, 60)),
        out.faults.empty() ? std::string("[]") : out.faults.substr(0, 60000),
        (answer.status == 0 ? answer.error : answer.body).substr(0, 60000),
        user});
    audit(db, user, "submission status asked", "submission " + id,
        "status " + std::to_string(out.http_status) + (out.known ?
        (out.accepted ? ", accepted" : ", not accepted") : ""));
    tx.commit();
    return out;
}

// The approvals and submissions of a report, and whether it may be sent.
std::string
sending_json(Database &db, long long report_id, const Send_roots &roots)
{
    const std::string id = std::to_string(report_id);
    Json out;
    Json approvals = Json::array();
    const Db_rows approved = db.query("SELECT id, purpose, sha256,"
        " user_name, approved_at, url FROM approval WHERE report_id = ?"
        " ORDER BY id", {id});
    for (const auto &row : approved.rows) {
        approvals.push_back({{"id", std::atoll(row.at(0).value_or("0")
            .c_str())}, {"purpose", row.at(1).value_or("")},
            {"sha256", row.at(2).value_or("")},
            {"user", row.at(3).value_or("")},
            {"at", row.at(4).value_or("")},
            {"stand_in", !is_mpc_address(row.at(5).value_or(""))},
            {"for_now", row.at(5).value_or("") ==
            address_now(row.at(1).value_or(""), roots)}});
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
            {"stand_in", !is_mpc_address(row.at(2).value_or(""))},
            {"sha256", row.at(3).value_or("")},
            {"at", row.at(4).value_or("")},
            {"received", row.at(5).value_or("0") == "1"},
            {"status", std::atoll(row.at(6).value_or("0").c_str())},
            {"answer", row.at(7).value_or("")},
            {"mpc_id", row.at(8) ? Json(*row.at(8)) : Json(nullptr)},
            {"error", row.at(9).value_or("")},
            {"user", row.at(10).value_or("")}});
        // What the MPC last said of it, if it was asked.
        const Db_rows status = db.query("SELECT asked_at, http_status,"
            " accepted, pipeline_entry_time, faults FROM submission_status"
            " WHERE submission_id = ? ORDER BY id DESC LIMIT 1",
            {row.at(0).value_or("0")});
        Json &last = submissions.back();
        if (status.rows.empty()) {
            last["status_asked"] = nullptr;
        } else {
            const auto &st = status.rows.front();
            const Json faults = Json::parse(st.at(4).value_or("[]"),
                nullptr, false);
            last["status_asked"] = {{"at", st.at(0).value_or("")},
                {"http_status", std::atoll(st.at(1).value_or("0").c_str())},
                {"accepted", st.at(2) ? Json(*st.at(2) == "1") :
                Json(nullptr)},
                {"pipeline_entry_time", st.at(3) ? Json(*st.at(3)) :
                Json(nullptr)},
                {"faults", faults.is_discarded() ? Json::array() : faults}};
        }
    }
    out["submissions"] = std::move(submissions);
    out["live_enabled"] = setting_on(db, k_setting_live);
    const Db_value sum = db.one("SELECT psv_sha256 FROM report WHERE id = ?",
        {id});
    out["test_received"] = sum && test_received(db, id, *sum, roots);
    out["sent_live"] = !already_sent_live(db, id, roots).empty();
    const std::optional<std::string> fault = report_send_fault(db, report_id);
    out["fault"] = fault && !fault->empty() ? Json(*fault) : Json(nullptr);
    return out.dump();
}

}  // namespace objectica
