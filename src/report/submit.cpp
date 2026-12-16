// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/submit.cpp
// Purpose:       Posting a report to the MPC's test endpoint and keeping
//                the record of it. See submit.hpp.
// Created:       2026-12-13
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "submit.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "json.hpp"
#include "sha256.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

constexpr const char *k_mpc_root = "https://minorplanetcenter.net";

}  // namespace

// The 8 object types of the upload form, by their values.
const std::vector<std::string> &
mpc_object_types()
{
    // The radio buttons of the MPC's upload form (evidence/mpc/
    // submit_xml.html), by their values.
    static const std::vector<std::string> types = {"unclassified", "neocp",
        "neo candidate", "neo", "new comet", "comet", "tno", "artsat"};
    return types;
}

// The root, trailing slashes removed, with /submit_xml_test or /submit_psv_test
// added. An empty test_root stands for the MPC's own.
std::string
test_submit_url(Report_form form, const std::string &test_root)
{
    std::string root = test_root.empty() ? k_mpc_root : test_root;
    while (!root.empty() && root.back() == '/') {
        root.pop_back();
    }
    return root + (form == Report_form::Xml ? "/submit_xml_test" :
        "/submit_psv_test");
}

namespace {

// What both endpoints ask of a request before it may leave; empty when it
// may, otherwise why not.
std::string
request_fault(const Submit_request &request)
{
    if (request.content.empty()) {
        return "there is no report to send";
    }
    if (request.contact.empty()) {
        return "the MPC requires an address to acknowledge to, and none is "
            "set";
    }
    if (request.message.empty()) {
        return "the MPC requires an acknowledgment message, and none is "
            "given";
    }
    const std::vector<std::string> &types = mpc_object_types();
    if (!request.object_type.empty() && std::find(types.begin(),
        types.end(), request.object_type) == types.end()) {
        return "'" + request.object_type + "' is not an object type of the "
            "MPC's form";
    }
    return std::string();
}

// Posts the form to `out.url` and fills in what came back.
void
post_form_to(Http &http, const Submit_request &request, Submit_result &out)
{
    Form_fields fields = {{"ack", request.message},
        {"ac2", request.contact}};
    if (!request.object_type.empty()) {
        fields.emplace_back("obj_type", request.object_type);
    }
    fields.emplace_back("source", request.content);
    const Http_response answer =
        http.post_multipart(out.url, fields, request.timeout_s);
    out.status = answer.status;
    if (answer.status == 0) {
        out.error = "the MPC did not answer: " + answer.error;
        return;
    }
    out.sent = true;
    out.answer = answer.body;
}

}  // namespace

// Posts a report to the test endpoint.
Submit_result
submit_to_test(Http &http, const Submit_request &request)
{
    Submit_result out;
    out.url = test_submit_url(request.form, request.test_root);
    out.error = request_fault(request);
    if (!out.error.empty()) {
        return out;
    }
    post_form_to(http, request, out);
    return out;
}

// True for the 4 addresses the MPC's own root gives.
bool
is_mpc_address(const std::string &url)
{
    for (const Report_form form : {Report_form::Xml, Report_form::Psv}) {
        if (url == test_submit_url(form, "") ||
            url == live_submit_url(form, "")) {
            return true;
        }
    }
    return false;
}

// The live address for a form: the MPC's, or a stand-in's.
std::string
live_submit_url(Report_form form, const std::string &live_root)
{
    std::string root = live_root.empty() ? k_mpc_root : live_root;
    while (!root.empty() && root.back() == '/') {
        root.pop_back();
    }
    return root + (form == Report_form::Xml ? "/submit_xml" : "/submit_psv");
}

// Posts a report to the live endpoint when both locks are open for the
// text given, and not otherwise.
Submit_result
submit_live(Http &http, const Submit_request &request,
    const Live_permit &permit)
{
    Submit_result out;
    out.url = live_submit_url(request.form, request.live_root);
    out.error = request_fault(request);
    if (!out.error.empty()) {
        return out;
    }
    if (!permit.live_enabled) {
        out.error = "live submission is not enabled in this installation";
        return out;
    }
    // The checksum is of the bytes about to be sent, taken here.
    if (permit.approved_sha256.empty() ||
        permit.approved_sha256 != sha256_of(request.content)) {
        out.error = "this text has not been approved for the live endpoint";
        return out;
    }
    if (!request.test_root.empty() && request.live_root.empty()) {
        out.error = "the test address is a stand-in and the live one is "
            "the MPC's own; set both to stand-ins for a rehearsal, or "
            "neither";
        return out;
    }
    post_form_to(http, request, out);
    return out;
}

// Writes the content under sent/, then adds the record to submissions.json
// through a .part file renamed into place. A submissions.json that is not a
// JSON array is left as it is and std::runtime_error is thrown.
void
record_submission(const std::string &dir, const Submit_record &record,
    const std::string &content, Report_form form)
{
    std::error_code ec;
    std::filesystem::create_directories(dir + "/sent", ec);
    const std::string kept = dir + "/sent/" + record.sha256 +
        (form == Report_form::Xml ? ".xml" : ".psv");
    {
        std::ofstream out(kept, std::ios::binary | std::ios::trunc);
        out << content;
        if (!out) {
            throw std::runtime_error(kept + ": cannot be written");
        }
    }
    const std::string path = dir + "/submissions.json";
    Json all = Json::array();
    {
        std::ifstream in(path);
        if (in) {
            const Json read = Json::parse(in, nullptr, false);
            if (!read.is_array()) {
                throw std::runtime_error(path + ": not a record of "
                    "submissions; it is left as it is and nothing is "
                    "added");
            }
            all = read;
        }
    }
    all.push_back({{"when_utc", record.when_utc}, {"url", record.url},
        {"file", record.file}, {"bytes", record.bytes},
        {"sha256", record.sha256}, {"observations", record.observations},
        {"message", record.message}, {"object_type", record.object_type},
        {"status", record.status}, {"answer", record.answer},
        {"error", record.error}});
    const std::string part = path + ".part";
    {
        std::ofstream out(part, std::ios::trunc);
        out << all.dump(1) << '\n';
        if (!out) {
            throw std::runtime_error(part + ": cannot be written");
        }
    }
    std::filesystem::rename(part, path, ec);
    if (ec) {
        throw std::runtime_error(path + ": cannot be replaced");
    }
}

// Reads submissions.json into records in the file's order; a missing key gives
// an empty or 0 value. Throws std::runtime_error when the file is not a JSON
// array.
std::vector<Submit_record>
read_submissions(const std::string &dir)
{
    std::vector<Submit_record> out;
    std::ifstream in(dir + "/submissions.json");
    if (!in) {
        return out;
    }
    const Json all = Json::parse(in, nullptr, false);
    if (!all.is_array()) {
        throw std::runtime_error(dir + "/submissions.json: not a record "
            "of submissions");
    }
    for (const Json &item : all) {
        Submit_record r;
        r.when_utc = item.value("when_utc", std::string());
        r.url = item.value("url", std::string());
        r.file = item.value("file", std::string());
        r.bytes = item.value("bytes", 0LL);
        r.sha256 = item.value("sha256", std::string());
        r.observations = item.value("observations", 0L);
        r.message = item.value("message", std::string());
        r.object_type = item.value("object_type", std::string());
        r.status = item.value("status", 0L);
        r.answer = item.value("answer", std::string());
        r.error = item.value("error", std::string());
        out.push_back(r);
    }
    return out;
}

}  // namespace objectica
