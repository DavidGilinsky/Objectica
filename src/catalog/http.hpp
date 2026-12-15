// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          http.hpp
// Purpose:       The one doorway to the network: a form posted to a service
//                and its answer. Catalog code is written against the
//                interface, so tests run with no network at all.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.3.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace objectica {

struct Http_response {
    long status = 0;        // the HTTP status; 0 when nothing came back
    std::string body;
    std::string error;      // why nothing came back, when status is 0
};

using Form_fields = std::vector<std::pair<std::string, std::string>>;

class Http {
public:
    virtual ~Http() = default;
    // A POST of form fields, URL-encoded. `timeout_s` is in seconds. When
    // nothing comes back the status is 0 and `error` says why.
    virtual Http_response post_form(const std::string &url,
        const Form_fields &fields, double timeout_s) = 0;
    // A request with a JSON body and the method named, as the Minor
    // Planet Center's API wants: it takes its parameters as JSON even on
    // a GET. A doorway that does not offer it answers with status 0.
    virtual Http_response
    send_json(const std::string &, const std::string &, const std::string &,
        double)
    {
        Http_response none;
        none.error = "this doorway sends no JSON requests";
        return none;
    }
    // A POST of form fields as multipart/form-data, each field's value
    // sent as it is, which is how the Minor Planet Center takes a report
    // ('curl -F "source=<file"'). A doorway that does not offer it
    // answers with status 0.
    virtual Http_response
    post_multipart(const std::string &, const Form_fields &, double)
    {
        Http_response none;
        none.error = "this doorway sends no multipart forms";
        return none;
    }
};

// Requests made with libcurl. What is sent is the form and a User-Agent of
// "objectica/<version>": no name, address, site or credential, and no
// cookies kept (requirement R-813).
class Curl_http : public Http {
public:
    // Form fields as application/x-www-form-urlencoded. No redirect is
    // followed, and the body is empty when the request fails.
    Http_response post_form(const std::string &url,
        const Form_fields &fields, double timeout_s) override;
    // `json_body` sent with `method` ("GET", "POST"...) and a JSON
    // content type. No redirect is followed.
    Http_response send_json(const std::string &method,
        const std::string &url, const std::string &json_body,
        double timeout_s) override;
    // Each field as 1 part of a multipart/form-data POST. No redirect is
    // followed.
    Http_response post_multipart(const std::string &url,
        const Form_fields &fields, double timeout_s) override;
};

// A file fetched to disk, for the data sets a person asks for by name.
// What is sent is the same User-Agent and nothing else, unless the caller
// gives an `agent_note`: that text is added to the User-Agent in
// parentheses. It exists for services that ask automated clients for a
// contact address, and holds only what the person installing Objectica
// entered for that service. A URL beginning file:// is read from this
// machine, which is how the tests run with no network.
struct Download_result {
    bool ok = false;
    std::string error;          // when not ok, why
    long long bytes = 0;        // the file's size on disk afterward
    long long expected = -1;    // the size the server stated, -1 if none
    bool resumed = false;       // an earlier part was continued
};

// The size the server states for a file, without fetching it; -1 if it
// states none or cannot be asked, with the reason in `error`.
long long remote_size(const std::string &url, std::string &error,
    const std::string &agent_note = std::string());

// Fetches `url` to `path`. A file already at `path` is taken as an earlier
// part of the same download and continued. `progress`, if given, is
// called now and then with the bytes on disk and the bytes expected.
// `stop`, if given, is asked now and then whether to give up: once it
// answers true the download ends as failed, and what arrived stays at
// `path` to be continued.
Download_result download_file(const std::string &url,
    const std::string &path,
    const std::function<void(long long, long long)> &progress,
    const std::string &agent_note = std::string(),
    const std::function<bool()> &stop = std::function<bool()>());

}  // namespace objectica
