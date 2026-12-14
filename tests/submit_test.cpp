// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/submit_test.cpp
// Purpose:       Tests of posting a report to the MPC's test endpoint and of
//                the record kept: what is asked of the network doorway,
//                when nothing may leave, and that the contact address goes
//                into the request and nowhere else.
// Created:       2026-12-13
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The network is never touched: a stand-in doorway records each request.
// The address used is an invented one under example.org. argv[1] is the
// values file (not used) and argv[2] a folder to write in.
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "submit.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

class Stand_in : public Http {
public:
    struct Request {
        std::string url;
        Form_fields fields;
    };
    std::vector<Request> requests;
    Http_response next;

    // Not used by submitting: answers with an empty response.
    Http_response
    post_form(const std::string &, const Form_fields &, double) override
    {
        return Http_response();
    }

    // Records the address and the form's fields and answers with `next`.
    Http_response
    post_multipart(const std::string &url, const Form_fields &fields,
        double) override
    {
        requests.push_back({url, fields});
        return next;
    }
};

// A request that may be sent: a short PSV text, a message and an invented
// contact address.
Submit_request
good_request()
{
    Submit_request r;
    r.content = "# version=2022\n# observatory\n! mpcCode XXX\n";
    r.form = Report_form::Psv;
    r.message = "a test";
    r.contact = "someone@example.org";
    return r;
}

// The whole content of a file; empty when it cannot be opened.
std::string
whole(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// test_submit_url must give the MPC's test endpoints for XML and PSV, or the
// same names under a stand-in server's root, and every address it makes
// must end in _test.
void
test_urls()
{
    test::check_eq(test_submit_url(Report_form::Xml, ""),
        std::string("https://minorplanetcenter.net/submit_xml_test"),
        "the MPC's test endpoint for XML");
    test::check_eq(test_submit_url(Report_form::Psv, ""),
        std::string("https://minorplanetcenter.net/submit_psv_test"),
        "the MPC's test endpoint for PSV");
    test::check_eq(test_submit_url(Report_form::Psv,
        "http://127.0.0.1:8123/"),
        std::string("http://127.0.0.1:8123/submit_psv_test"),
        "a stand-in server's root, with the same name added");
    // No address this code makes is a live endpoint: every one ends in
    // _test.
    for (const Report_form form : {Report_form::Xml, Report_form::Psv}) {
        for (const char *root : {"", "https://minorplanetcenter.net",
            "http://127.0.0.1:1"}) {
            const std::string url = test_submit_url(form, root);
            test::check(url.size() > 5 &&
                url.compare(url.size() - 5, 5, "_test") == 0,
                "the address ends in _test: " + url);
        }
    }
}

// A post must go to the test endpoint of the report's form with the fields
// of the MPC's form, and the answer, a refusal or no answer be passed on. A
// request with no contact, no message, no report or an unknown object type
// is refused before anything leaves.
void
test_post()
{
    Stand_in net;
    net.next.status = 200;
    net.next.body = "Submission ID is abc123\n";
    Submit_request request = good_request();
    request.object_type = "neo";
    const Submit_result got = submit_to_test(net, request);
    test::check(got.sent && got.status == 200 &&
        got.answer == "Submission ID is abc123\n" && got.error.empty(),
        "an answer comes back as it was given");
    test::check_eq(net.requests.size(), std::size_t(1), "1 request");
    if (net.requests.size() == 1) {
        const Stand_in::Request &r = net.requests[0];
        test::check_eq(r.url,
            std::string("https://minorplanetcenter.net/submit_psv_test"),
            "to the test endpoint of the report's form");
        const Form_fields want = {{"ack", "a test"},
            {"ac2", "someone@example.org"}, {"obj_type", "neo"},
            {"source", request.content}};
        test::check(r.fields == want,
            "the 4 fields of the MPC's form, the report's text whole");
    }
    // With no object type, none is sent.
    request.object_type.clear();
    request.form = Report_form::Xml;
    submit_to_test(net, request);
    test::check(net.requests.back().fields.size() == 3 &&
        net.requests.back().url ==
        "https://minorplanetcenter.net/submit_xml_test",
        "no object type given, 3 fields; XML to the XML endpoint");

    // The MPC refusing is still an answer, and is passed on.
    net.next.status = 400;
    net.next.body = "missing ack";
    const Submit_result refused = submit_to_test(net, good_request());
    test::check(refused.sent && refused.status == 400 &&
        refused.answer == "missing ack",
        "a refusal is an answer, with its status");
    // No answer at all.
    net.next.status = 0;
    net.next.error = "no route";
    const Submit_result silent = submit_to_test(net, good_request());
    test::check(!silent.sent && silent.error ==
        "the MPC did not answer: no route", "no answer is said");

    // What must be there before anything leaves.
    const std::size_t before = net.requests.size();
    struct {
        const char *what;
        void (*spoil)(Submit_request &);
        const char *words;
    } cases[] = {
        {"no contact address", [](Submit_request &r) { r.contact.clear(); },
            "requires an address"},
        {"no message", [](Submit_request &r) { r.message.clear(); },
            "requires an acknowledgment message"},
        {"no report", [](Submit_request &r) { r.content.clear(); },
            "no report to send"},
        {"an object type the form lacks",
            [](Submit_request &r) { r.object_type = "planet"; },
            "not an object type"},
    };
    for (const auto &c : cases) {
        Submit_request r = good_request();
        c.spoil(r);
        const Submit_result got_none = submit_to_test(net, r);
        test::check(!got_none.sent && got_none.error.find(c.words) !=
            std::string::npos, std::string(c.what) + " is refused");
    }
    test::check_eq(net.requests.size(), before,
        "and in none of those cases did a request leave");
    test::check_eq(mpc_object_types().size(), std::size_t(8),
        "the 8 object types of the MPC's form");
}

// In a folder under `root`: 2 posts recorded must read back oldest first
// with the text sent kept under its digest, the contact address must be in
// no file, and a record file that is no list must not be overwritten.
void
test_record(const std::string &root)
{
    const std::string dir = root + "/submit_test_record";
    std::filesystem::remove_all(dir);
    test::check(read_submissions(dir).empty(),
        "no folder, no records, and no error");
    Submit_record a;
    a.when_utc = "2026-12-13T10:00:00Z";
    a.url = "https://minorplanetcenter.net/submit_psv_test";
    a.file = "night.psv";
    a.bytes = 46;
    a.sha256 = "aaaa";
    a.observations = 3;
    a.message = "a test";
    a.status = 200;
    a.answer = "Submission ID is abc123\n";
    record_submission(dir, a, "the text sent", Report_form::Psv);
    Submit_record b = a;
    b.when_utc = "2026-12-13T11:00:00Z";
    b.sha256 = "bbbb";
    b.status = 0;
    b.answer.clear();
    b.error = "the MPC did not answer: no route";
    b.object_type = "neo";
    record_submission(dir, b, "<ades/>", Report_form::Xml);

    const std::vector<Submit_record> got = read_submissions(dir);
    test::check_eq(got.size(), std::size_t(2), "2 records, oldest first");
    if (got.size() == 2) {
        test::check(got[0].when_utc == a.when_utc && got[0].url == a.url &&
            got[0].file == "night.psv" && got[0].bytes == 46 &&
            got[0].sha256 == "aaaa" && got[0].observations == 3 &&
            got[0].message == "a test" && got[0].status == 200 &&
            got[0].answer == a.answer && got[0].error.empty(),
            "the first record as written");
        test::check(got[1].status == 0 && got[1].error == b.error &&
            got[1].object_type == "neo", "a post that got no answer is "
            "recorded too");
    }
    test::check_eq(whole(dir + "/sent/aaaa.psv"),
        std::string("the text sent"), "the text sent is kept by its digest");
    test::check_eq(whole(dir + "/sent/bbbb.xml"), std::string("<ades/>"),
        "with the ending of its form");
    // The contact address is in the request and nowhere on disk.
    Stand_in net;
    net.next.status = 200;
    const Submit_request request = good_request();
    submit_to_test(net, request);
    bool on_disk = false;
    for (const auto &entry :
        std::filesystem::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file() && whole(entry.path().string())
            .find("someone@example.org") != std::string::npos) {
            on_disk = true;
        }
    }
    test::check(!on_disk, "the contact address is in no file of the "
        "record");

    // A record file that is something else is left alone.
    {
        std::ofstream spoil(dir + "/submissions.json", std::ios::trunc);
        spoil << "{\"not\": \"a list\"}";
    }
    bool threw = false;
    try {
        record_submission(dir, a, "x", Report_form::Psv);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw && whole(dir + "/submissions.json") ==
        "{\"not\": \"a list\"}", "a file that is no record is not "
        "overwritten");
    std::filesystem::remove_all(dir);
}

}  // namespace

// Runs the submit tests against a stand-in doorway. The second argument, if
// given, is the folder to write in (default the current folder).
int
main(int argc, char **argv)
{
    test_urls();
    test_post();
    test_record(argc > 2 ? argv[2] : ".");
    return test::test_result();
}
